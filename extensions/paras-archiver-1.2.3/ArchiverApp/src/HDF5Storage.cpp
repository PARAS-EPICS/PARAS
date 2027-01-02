// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file HDF5Storage.cpp
 * @brief PARAS hybrid waveform storage.
 *
 * Layout appendable-v3 stores one appendable, chunked stream per PV and
 * waveform length:
 *   /waveforms/\<encoded-pv>/length_\<N>/samples       [records, N]
 *   /waveforms/\<encoded-pv>/length_\<N>/timestamp_ns  [records]
 *   /waveforms/\<encoded-pv>/length_\<N>/sample_count  [records]
 *   /waveforms/\<encoded-pv>/length_\<N>/sequence       [records]
 *   /waveforms/\<encoded-pv>/length_\<N>/acquisition   [records]
 *   /waveforms/\<encoded-pv>/length_\<N>/event_id       [records]
 *   /waveforms/\<encoded-pv>/length_\<N>/alarm_severity [records] int16, -1 = not recorded
 *   /waveforms/\<encoded-pv>/length_\<N>/alarm_status   [records] int16, -1 = not recorded
 *   /waveforms/\<encoded-pv>/length_\<N>/commit         [records]
 *
 * commit is 0 while a row is being written and 1 after all row data has
 * been flushed. Recovery retains only the contiguous prefix of committed rows.
 * event_id is a deterministic hash of the original archive document. It is
 * retained in the file and indexed in memory on open so spool replay does not
 * append the same snapshot twice. Only the most recent kRecentIds ids of each
 * stream are kept in memory: spool replay only re-sends recent documents, so
 * memory stays bounded however long the archiver runs.
 *
 * A numeric waveform is stored in HDF5 only (the split-storage policy):
 * MongoDB gets scalars, strings, structures and connection events. With
 * storage.waveform_references the metadata store also receives the document
 * without its sample array (and "structure"), carrying a "waveform" reference
 * to the HDF5 row. alarm_severity/alarm_status were added in 2.17.2: a stream
 * written before gets them on open, its older rows marked -1.
 */
#include "Archiver.h"
#include "Json.h"
#include "DBJson.h"

#ifdef PARAS_WITH_HDF5
#include <hdf5.h>
#endif

#include <cstdio>
#include <cerrno>
#include <cstring>
#include <map>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <iomanip>
#include <sstream>
#include <limits>
#include <cstdlib>
#include <deque>
#include <unordered_map>
#include <algorithm>

namespace paras {
namespace archiver {

#ifdef PARAS_WITH_HDF5
namespace {

const std::size_t kRecentIds = 8192;

/**
 * @brief HDF5 identifies files, groups and datasets by integer handles that
 *        must be closed.
 *
 * H5Handle closes its handle in its destructor (RAII), so no path through the
 * code can leak one.
 */
class H5Handle
{
public:
    H5Handle(hid_t id = -1, herr_t (*closeFn)(hid_t) = 0) : id_(id), close_(closeFn) {}
    /** @brief Closes the HDF5 object if open. */
    ~H5Handle() { if(id_ >= 0 && close_) close_(id_); }
    /** @brief The HDF5 id. */
    operator hid_t() const { return id_; }
    /** @brief True for an open object. */
    bool valid() const { return id_ >= 0; }
    /** @brief The HDF5 id. */
    hid_t get() const { return id_; }
private:
    hid_t id_;
    herr_t (*close_)(hid_t);
    H5Handle(const H5Handle&);
    H5Handle& operator=(const H5Handle&);
};

/** @brief Append `value` as a quoted JSON string. */
void quoteJson(std::string& out, const std::string& value)
{
    out += '"';
    for(std::size_t i = 0; i < value.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(value[i]);
        if(c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if(c == '\n') out += "\\n";
        else if(c == '\r') out += "\\r";
        else if(c == '\t') out += "\\t";
        else if(c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
        else out += static_cast<char>(c);
    }
    out += '"';
}

/** @brief Append a JSON value as text. */
void encodeJson(std::string& out, const JsonValue& v)
{
    switch(v.type)
    {
    case JsonValue::NUL: out += "null"; break;
    case JsonValue::BOOL: out += v.boolean ? "true" : "false"; break;
    case JsonValue::NUMBER: { std::ostringstream s; s << std::setprecision(17) << v.number; out += s.str(); break; }
    case JsonValue::STRING: quoteJson(out, v.text); break;
    case JsonValue::ARRAY:
        out += '[';
        for(std::size_t i = 0; i < v.items.size(); ++i) { if(i) out += ','; encodeJson(out, v.items[i]); }
        out += ']'; break;
    case JsonValue::OBJECT:
        out += '{';
        for(std::size_t i = 0; i < v.members.size(); ++i)
        { if(i) out += ','; quoteJson(out, v.members[i].first); out += ':'; encodeJson(out, v.members[i].second); }
        out += '}'; break;
    }
}

/** @brief A 64-bit FNV-1a hash of a document (its waveform id). */
uint64_t hashDocument(const std::string& s)
{
    uint64_t h = 1469598103934665603ULL;
    for(std::size_t i = 0; i < s.size(); ++i) { h ^= static_cast<unsigned char>(s[i]); h *= 1099511628211ULL; }
    return h;
}

/** @brief `id` as 16 hex digits. */
std::string hexId(uint64_t id)
{ std::ostringstream s; s << std::hex << std::setw(16) << std::setfill('0') << id; return s.str(); }

/** @brief A PV name made safe as an HDF5 group name (%-encoded). */
std::string encodePath(const std::string& value)
{
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for(std::size_t i = 0; i < value.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(value[i]);
        if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-') out += static_cast<char>(c);
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out.empty() ? std::string("unnamed") : out;
}

/** @brief Whether `path` exists in `loc` (HDF5 errors silenced). */
htri_t linkExists(hid_t loc, const std::string& path)
{
    htri_t result = 0;
    H5E_BEGIN_TRY { result = H5Lexists(loc, path.c_str(), H5P_DEFAULT); } H5E_END_TRY;
    return result;
}

/** @brief Create group `path` if it does not exist. */
bool ensureGroup(hid_t file, const std::string& path, std::string& error)
{
    if(linkExists(file, path) > 0) return true;
    H5Handle group(H5Gcreate2(file, path.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Gclose);
    if(!group.valid()) { error = "HDF5: cannot create group " + path; return false; }
    return true;
}

/** @brief Create the directory of `file` if needed. */
bool ensureParentDirectory(const std::string& file, std::string& error)
{
    const std::string::size_type slash = file.find_last_of('/');
    if(slash == std::string::npos) return true;
    const std::string parent = file.substr(0, slash);
    if(parent.empty()) return true;
    std::string path;
    std::size_t pos = 0;
    if(parent[0] == '/') { path = "/"; pos = 1; }
    while(pos <= parent.size())
    {
        const std::size_t end = parent.find('/', pos);
        const std::string part = parent.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        if(!part.empty())
        {
            if(path.size() > 1 && path[path.size()-1] != '/') path += '/';
            path += part;
            if(::mkdir(path.c_str(), 0775) != 0 && errno != EEXIST)
            { error = "HDF5: cannot create directory " + path + ": " + std::strerror(errno); return false; }
        }
        if(end == std::string::npos) break;
        pos = end + 1;
    }
    return true;
}

/** @brief The member `key` of an object value, or null. */
const JsonValue* nested(const JsonValue* v, const char* key)
{ return v && v->type == JsonValue::OBJECT ? v->get(key) : 0; }

/** @brief A document's time (t.$date) in nanoseconds. */
int64_t timestampNs(const JsonValue& doc)
{
    const JsonValue* t = doc.get("t");
    const JsonValue* date = nested(t, "$date");
    const JsonValue* numberLong = nested(date, "$numberLong");
    const JsonValue* nsec = doc.get("nsec");
    int64_t ms = 0;
    if(numberLong && numberLong->type == JsonValue::STRING)
    { try { ms = static_cast<int64_t>(std::strtoll(numberLong->text.c_str(), 0, 10)); } catch(...) { ms = 0; } }
    else if(date && date->type == JsonValue::NUMBER) ms = static_cast<int64_t>(date->number);
    const int64_t ns = nsec && nsec->type == JsonValue::NUMBER ? static_cast<int64_t>(nsec->number) : (ms % 1000) * 1000000;
    return (ms / 1000) * 1000000000LL + ns;
}

/**
 * @brief The open datasets of one PV and waveform length, appended row by row.
 */
struct Stream
{
    std::string groupPath;
    std::string pv;
    std::size_t points;
    hsize_t rows;
    hid_t samples;
    hid_t timestamps;
    hid_t sampleCount;
    hid_t sequence;
    hid_t acquisition;
    hid_t eventIds;
    hid_t severity;
    hid_t status;
    hid_t commit;
    uint64_t nextSequence;
    std::unordered_map<std::string, hsize_t> recentIds;   ///< event id -> row
    std::deque<std::string> recentOrder;                  ///< oldest first
    /** @brief Not open. */
    Stream() : points(0), rows(0), samples(-1), timestamps(-1), sampleCount(-1),
               sequence(-1), acquisition(-1), eventIds(-1), severity(-1), status(-1), commit(-1), nextSequence(0) {}
    /** @brief Closes the datasets. */
    ~Stream()
    {
        if(samples >= 0) H5Dclose(samples);
        if(timestamps >= 0) H5Dclose(timestamps);
        if(sampleCount >= 0) H5Dclose(sampleCount);
        if(sequence >= 0) H5Dclose(sequence);
        if(acquisition >= 0) H5Dclose(acquisition);
        if(eventIds >= 0) H5Dclose(eventIds);
        if(severity >= 0) H5Dclose(severity);
        if(status >= 0) H5Dclose(status);
        if(commit >= 0) H5Dclose(commit);
    }
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;
};

/**
 * @brief An extendible, chunked dataset: HDF5 can only grow a dataset that was
 *        created chunked with an unlimited maximum size.
 */
bool createExtendible1D(hid_t group, const char* name, hid_t type, hsize_t chunk, hid_t& out, std::string& error,
                        hsize_t rows = 0, const int16_t* fill = 0)
{
    hsize_t dims[1] = {rows}, maxdims[1] = {H5S_UNLIMITED}, chunks[1] = {chunk};
    H5Handle space(H5Screate_simple(1, dims, maxdims), H5Sclose);
    H5Handle dcpl(H5Pcreate(H5P_DATASET_CREATE), H5Pclose);
    if(!space.valid() || !dcpl.valid() || H5Pset_chunk(dcpl, 1, chunks) < 0 ||
       (fill && H5Pset_fill_value(dcpl, H5T_NATIVE_INT16, fill) < 0))
    { error = std::string("HDF5: cannot configure dataset ") + name; return false; }
    out = H5Dcreate2(group, name, type, space, H5P_DEFAULT, dcpl, H5P_DEFAULT);
    if(out < 0) { error = std::string("HDF5: cannot create dataset ") + name; return false; }
    return true;
}

/**
 * @brief Open or create the datasets of PV `pv` for waveforms of `points`
 *        points.
 */
bool createStream(hid_t file, const std::string& pv, std::size_t points,
                  std::map<std::string, std::unique_ptr<Stream> >& streams,
                  std::string& error)
{
    std::ostringstream path;
    path << "/waveforms/" << encodePath(pv) << "/length_" << points;
    const std::string groupPath = path.str();
    if(!ensureGroup(file, "/waveforms", error) ||
       !ensureGroup(file, "/waveforms/" + encodePath(pv), error) ||
       !ensureGroup(file, groupPath, error)) return false;

    std::unique_ptr<Stream> stream(new Stream());
    stream->groupPath = groupPath; stream->pv = pv; stream->points = points;
    H5Handle group(H5Gopen2(file, groupPath.c_str(), H5P_DEFAULT), H5Gclose);
    if(!group.valid()) { error = "HDF5: cannot open stream group " + groupPath; return false; }

    if(linkExists(group, "samples") > 0)
    {
        stream->samples = H5Dopen2(group, "samples", H5P_DEFAULT);
        stream->timestamps = H5Dopen2(group, "timestamp_ns", H5P_DEFAULT);
        stream->sampleCount = H5Dopen2(group, "sample_count", H5P_DEFAULT);
        stream->sequence = H5Dopen2(group, "sequence", H5P_DEFAULT);
        stream->acquisition = H5Dopen2(group, "acquisition", H5P_DEFAULT);
        stream->eventIds = H5Dopen2(group, "event_id", H5P_DEFAULT);
        stream->commit = H5Dopen2(group, "commit", H5P_DEFAULT);
        if(stream->samples < 0 || stream->timestamps < 0 || stream->sampleCount < 0 ||
           stream->sequence < 0 || stream->acquisition < 0 || stream->eventIds < 0 ||
           stream->commit < 0)
        {
            error = "HDF5: incomplete appendable-v3 stream " + groupPath +
                    " (commit dataset required; use a new v3 archive file for v2 data)";
            return false;
        }
        H5Handle space(H5Dget_space(stream->samples), H5Sclose);
        hsize_t dims[2] = {0, 0};
        if(!space.valid() || H5Sget_simple_extent_ndims(space) != 2 ||
           H5Sget_simple_extent_dims(space, dims, 0) < 0 || dims[1] != points)
        { error = "HDF5: incompatible samples dimensions in " + groupPath; return false; }

        // Alarm columns (2.17.2): a stream written without them gets them now,
        // its existing rows filled with -1 (not recorded).
        const int16_t notRecorded = -1;
        if(linkExists(group, "alarm_severity") > 0)
            stream->severity = H5Dopen2(group, "alarm_severity", H5P_DEFAULT);
        else if(!createExtendible1D(group, "alarm_severity", H5T_STD_I16LE, 256, stream->severity, error, dims[0], &notRecorded))
            return false;
        if(linkExists(group, "alarm_status") > 0)
            stream->status = H5Dopen2(group, "alarm_status", H5P_DEFAULT);
        else if(!createExtendible1D(group, "alarm_status", H5T_STD_I16LE, 256, stream->status, error, dims[0], &notRecorded))
            return false;
        if(stream->severity < 0 || stream->status < 0)
        { error = "HDF5: cannot open alarm columns of " + groupPath; return false; }

        hid_t parallel[8] = { stream->timestamps, stream->sampleCount, stream->sequence,
                              stream->acquisition, stream->eventIds, stream->severity, stream->status,
                              stream->commit };
        hsize_t commonRows = dims[0];
        for(int k = 0; k < 8; ++k)
        {
            H5Handle ps(H5Dget_space(parallel[k]), H5Sclose);
            hsize_t pd[1] = {0};
            if(!ps.valid() || H5Sget_simple_extent_ndims(ps) != 1 ||
               H5Sget_simple_extent_dims(ps, pd, 0) < 0)
            { error = "HDF5: cannot inspect recovery extent " + groupPath; return false; }
            if(pd[0] < commonRows) commonRows = pd[0];
        }

        std::vector<uint8_t> markers(static_cast<std::size_t>(commonRows), 0);
        if(commonRows > 0)
        {
            H5Handle commitSpace(H5Dget_space(stream->commit), H5Sclose);
            hsize_t markerStart[1] = {0}, markerCount[1] = {commonRows};
            H5Handle markerMemSpace(H5Screate_simple(1, markerCount, 0), H5Sclose);
            if(!commitSpace.valid() || !markerMemSpace.valid() ||
               H5Sselect_hyperslab(commitSpace, H5S_SELECT_SET, markerStart, 0,
                                   markerCount, 0) < 0 ||
               H5Dread(stream->commit, H5T_NATIVE_UINT8, markerMemSpace, commitSpace,
                       H5P_DEFAULT, markers.data()) < 0)
            { error = "HDF5: cannot read commit markers " + groupPath; return false; }
        }
        hsize_t validRows = 0;
        while(validRows < commonRows && markers[static_cast<std::size_t>(validRows)] == 1)
            ++validRows;

        if(validRows != dims[0] || validRows != commonRows)
        {
            hsize_t sd[2] = {validRows, static_cast<hsize_t>(points)};
            if(H5Dset_extent(stream->samples, sd) < 0)
            { error = "HDF5: cannot recover samples extent " + groupPath; return false; }
            hsize_t oneDim[1] = {validRows};
            for(int k = 0; k < 8; ++k)
                if(H5Dset_extent(parallel[k], oneDim) < 0)
                { error = "HDF5: cannot recover metadata/commit extent " + groupPath; return false; }
            if(H5Fflush(file, H5F_SCOPE_GLOBAL) < 0)
            { error = "HDF5: cannot flush recovered stream " + groupPath; return false; }
        }
        stream->rows = validRows;

        if(stream->rows > 0)
        {
            uint64_t lastSequence = 0;
            H5Handle seqSpace(H5Dget_space(stream->sequence), H5Sclose);
            hsize_t start[1] = {stream->rows - 1}, count[1] = {1};
            H5Handle memSpace(H5Screate_simple(1, count, 0), H5Sclose);
            if(!seqSpace.valid() || !memSpace.valid() ||
               H5Sselect_hyperslab(seqSpace, H5S_SELECT_SET, start, 0, count, 0) < 0 ||
               H5Dread(stream->sequence, H5T_NATIVE_UINT64, memSpace, seqSpace,
                       H5P_DEFAULT, &lastSequence) < 0)
            { error = "HDF5: cannot recover last sequence " + groupPath; return false; }
            if(lastSequence == std::numeric_limits<uint64_t>::max())
            { error = "HDF5: sequence number exhausted " + groupPath; return false; }
            stream->nextSequence = lastSequence + 1;
        }
    }
    else
    {
        hsize_t dims[2] = {0, static_cast<hsize_t>(points)};
        hsize_t maxdims[2] = {H5S_UNLIMITED, static_cast<hsize_t>(points)};
        hsize_t chunks[2] = {16, static_cast<hsize_t>(points)};
        H5Handle space(H5Screate_simple(2, dims, maxdims), H5Sclose);
        H5Handle dcpl(H5Pcreate(H5P_DATASET_CREATE), H5Pclose);
        if(!space.valid() || !dcpl.valid() || H5Pset_chunk(dcpl, 2, chunks) < 0 ||
           H5Pset_shuffle(dcpl) < 0 || H5Pset_deflate(dcpl, 1) < 0)
        { error = "HDF5: cannot configure appendable samples dataset"; return false; }
        stream->samples = H5Dcreate2(group, "samples", H5T_IEEE_F64LE, space, H5P_DEFAULT, dcpl, H5P_DEFAULT);
        if(stream->samples < 0) { error = "HDF5: cannot create samples dataset"; return false; }
        if(!createExtendible1D(group, "timestamp_ns", H5T_STD_I64LE, 256, stream->timestamps, error) ||
           !createExtendible1D(group, "sample_count", H5T_STD_U32LE, 256, stream->sampleCount, error) ||
           !createExtendible1D(group, "sequence", H5T_STD_U64LE, 256, stream->sequence, error) ||
           !createExtendible1D(group, "acquisition", H5T_STD_U8LE, 256, stream->acquisition, error) ||
           !createExtendible1D(group, "alarm_severity", H5T_STD_I16LE, 256, stream->severity, error) ||
           !createExtendible1D(group, "alarm_status", H5T_STD_I16LE, 256, stream->status, error) ||
           !createExtendible1D(group, "commit", H5T_STD_U8LE, 256, stream->commit, error)) return false;
        H5Handle strType(H5Tcopy(H5T_C_S1), H5Tclose);
        if(!strType.valid() || H5Tset_size(strType, 17) < 0 || H5Tset_strpad(strType, H5T_STR_NULLTERM) < 0 ||
           !createExtendible1D(group, "event_id", strType, 256, stream->eventIds, error)) return false;
    }
    streams[groupPath] = std::move(stream);
    return true;
}

/** @brief Append one value to a 1-D dataset at `row`. */
bool append1D(hid_t dataset, hsize_t row, hid_t memType, const void* value)
{
    hsize_t dims[1] = {row + 1};
    if(H5Dset_extent(dataset, dims) < 0) return false;
    H5Handle fileSpace(H5Dget_space(dataset), H5Sclose);
    hsize_t start[1] = {row}, count[1] = {1};
    H5Handle memSpace(H5Screate_simple(1, count, 0), H5Sclose);
    return fileSpace.valid() && memSpace.valid() && H5Sselect_hyperslab(fileSpace, H5S_SELECT_SET, start, 0, count, 0) >= 0 &&
           H5Dwrite(dataset, memType, memSpace, fileSpace, H5P_DEFAULT, value) >= 0;
}

/**
 * @brief Append one waveform: mark its commit flag 0, write the row's data,
 *        flush, then set commit to 1 and flush again.
 *
 * After a crash, only the committed rows are trusted.
 */
bool appendStream(hid_t file, Stream& s, const std::vector<double>& samples, int64_t timestamp,
                  const std::string& eventId, uint8_t acquisition, int16_t severity, int16_t status,
                  hsize_t& row, std::string& error)
{
    row = s.rows;
    if(s.nextSequence == std::numeric_limits<uint64_t>::max())
    { error = "HDF5: sequence number exhausted " + s.groupPath; return false; }

    uint8_t marker = 0;
    if(!append1D(s.commit, row, H5T_NATIVE_UINT8, &marker))
    { error = "HDF5: cannot create uncommitted row marker " + s.groupPath; return false; }

    hsize_t dims[2] = {row + 1, static_cast<hsize_t>(s.points)};
    if(H5Dset_extent(s.samples, dims) < 0)
    { error = "HDF5: cannot extend samples dataset " + s.groupPath; return false; }
    H5Handle fileSpace(H5Dget_space(s.samples), H5Sclose);
    hsize_t start[2] = {row, 0}, count[2] = {1, static_cast<hsize_t>(s.points)};
    H5Handle memSpace(H5Screate_simple(2, count, 0), H5Sclose);
    if(!fileSpace.valid() || !memSpace.valid() ||
       H5Sselect_hyperslab(fileSpace, H5S_SELECT_SET, start, 0, count, 0) < 0 ||
       H5Dwrite(s.samples, H5T_NATIVE_DOUBLE, memSpace, fileSpace, H5P_DEFAULT, samples.data()) < 0)
    { error = "HDF5: cannot append samples " + s.groupPath; return false; }

    uint32_t n = static_cast<uint32_t>(samples.size());
    uint64_t seq = s.nextSequence;
    char id[17]; std::memset(id, 0, sizeof id); std::memcpy(id, eventId.c_str(), eventId.size() < 16 ? eventId.size() : 16);
    H5Handle idType(H5Tcopy(H5T_C_S1), H5Tclose);
    if(!idType.valid() || H5Tset_size(idType, 17) < 0)
    { error = "HDF5: cannot configure event ID datatype"; return false; }
    if(!append1D(s.timestamps, row, H5T_NATIVE_INT64, &timestamp) ||
       !append1D(s.sampleCount, row, H5T_NATIVE_UINT32, &n) ||
       !append1D(s.sequence, row, H5T_NATIVE_UINT64, &seq) ||
       !append1D(s.acquisition, row, H5T_NATIVE_UINT8, &acquisition) ||
       !append1D(s.severity, row, H5T_NATIVE_INT16, &severity) ||
       !append1D(s.status, row, H5T_NATIVE_INT16, &status) ||
       !append1D(s.eventIds, row, idType, id))
    { error = "HDF5: cannot append waveform metadata " + s.groupPath; return false; }

    if(H5Fflush(file, H5F_SCOPE_GLOBAL) < 0)
    { error = "HDF5: data flush failed " + s.groupPath; return false; }

    marker = 1;
    if(!append1D(s.commit, row, H5T_NATIVE_UINT8, &marker))
    { error = "HDF5: cannot commit waveform row " + s.groupPath; return false; }
    if(H5Fflush(file, H5F_SCOPE_GLOBAL) < 0)
    { error = "HDF5: commit flush failed " + s.groupPath; return false; }

    ++s.rows;
    ++s.nextSequence;
    return true;
}

/** @brief Create the directory of `file` if needed. */
bool ensureParent(const std::string& file, std::string& error) { return ensureParentDirectory(file, error); }

/**
 * @brief Remember that document `id` is at `row` (recent ids, to skip
 *        duplicates on replay).
 */
void rememberId(Stream& s, const std::string& id, hsize_t row)
{
    if(s.recentIds.insert(std::make_pair(id, row)).second)
    {
        s.recentOrder.push_back(id);
        if(s.recentOrder.size() > kRecentIds)
        {
            s.recentIds.erase(s.recentOrder.front());
            s.recentOrder.pop_front();
        }
    }
}

/** @brief A JSON string value. */
JsonValue textValue(const std::string& text)
{ JsonValue v; v.type = JsonValue::STRING; v.text = text; return v; }

/** @brief A JSON number value. */
JsonValue numberValue(double number)
{ JsonValue v; v.type = JsonValue::NUMBER; v.number = number; return v; }

/**
 * @brief Hybrid storage: waveforms into HDF5, everything else (and references
 *        to the waveforms) into the metadata store.
 */
class HybridStorage : public Storage
{
public:
    /** @brief Waveforms per `c`, other documents to `metadata`. */
    HybridStorage(const StorageConfig& c, std::unique_ptr<Storage> metadata)
        : config_(c), metadata_(std::move(metadata)), file_(-1) {}
    /** @brief Flushes and closes the file. */
    ~HybridStorage() { closeFile(); }

    /**
     * @brief Split each batch: numeric waveforms to the HDF5 file, everything
     *        else to the metadata store.
     *
     * A document already in the file (same event id, as after a spool replay)
     * is not appended again.
     */
    bool write(const std::vector<std::string>& documents, std::string& error) override
    {
        if(!openFile(error)) return false;
        std::vector<std::string> metadata;
        metadata.reserve(documents.size());
        for(std::size_t i = 0; i < documents.size(); ++i)
        {
            JsonValue doc; std::string parseError;
            if(!parseJson(documents[i], doc, parseError) || doc.type != JsonValue::OBJECT)
            { error = "hybrid storage: invalid archive JSON: " + parseError; return false; }
            const JsonValue* value = doc.get("value");
            const JsonValue* event = doc.get("event");
            const JsonValue* pvValue = nested(doc.get("meta"), "pv");
            std::vector<double> samples;
            bool waveform = event && event->type == JsonValue::STRING && event->text == "value" &&
                            pvValue && pvValue->type == JsonValue::STRING &&
                            value && value->type == JsonValue::ARRAY && value->items.size() > 1;
            if(waveform)
            {
                samples.reserve(value->items.size());
                for(std::size_t j = 0; j < value->items.size() && waveform; ++j)
                {
                    if(value->items[j].type != JsonValue::NUMBER) waveform = false;
                    else samples.push_back(value->items[j].number);
                }
            }
            if(!waveform)
            {
                metadata.push_back(documents[i]);   // scalars, strings, events: unchanged
                continue;
            }

            const std::string id = hexId(hashDocument(documents[i]));
            std::ostringstream gp; gp << "/waveforms/" << encodePath(pvValue->text) << "/length_" << samples.size();
            const std::string groupPath = gp.str();
            std::map<std::string, std::unique_ptr<Stream> >::iterator found = streams_.find(groupPath);
            if(found == streams_.end())
            {
                if(!createStream(file_, pvValue->text, samples.size(), streams_, error)) return false;
                found = streams_.find(groupPath);
                if(found == streams_.end()) { error = "HDF5: stream registration failed"; return false; }
                if(!indexExisting(*found->second, error)) return false;
            }
            Stream& stream = *found->second;
            hsize_t row = 0;
            std::unordered_map<std::string, hsize_t>::const_iterator existing = stream.recentIds.find(id);
            if(existing != stream.recentIds.end())
                row = existing->second;            // replayed from the spool: already in HDF5
            else
            {
                const JsonValue* acquisitionValue = doc.get("acquisition");
                const uint8_t acq = acquisitionValue && acquisitionValue->type == JsonValue::STRING &&
                                    acquisitionValue->text == "scan" ? 1 : 0;
                const JsonValue* sev = doc.get("severity");
                const JsonValue* sta = doc.get("status");
                const int16_t severity = sev && sev->type == JsonValue::NUMBER ? static_cast<int16_t>(sev->number) : -1;
                const int16_t status = sta && sta->type == JsonValue::NUMBER ? static_cast<int16_t>(sta->number) : -1;
                if(!appendStream(file_, stream, samples, timestampNs(doc), id, acq, severity, status, row, error))
                    return false;
                rememberId(stream, id, row);
            }
            if(!config_.waveformReferences)
                continue;                          // split storage: samples and alarm in HDF5 only

            JsonValue ref; ref.type = JsonValue::OBJECT;
            ref.members.push_back(std::make_pair("file", textValue(config_.waveformFile)));
            ref.members.push_back(std::make_pair("group", textValue(groupPath)));
            ref.members.push_back(std::make_pair("dataset", textValue(groupPath + "/samples")));
            ref.members.push_back(std::make_pair("row", numberValue(static_cast<double>(row))));
            ref.members.push_back(std::make_pair("points", numberValue(static_cast<double>(samples.size()))));
            ref.members.push_back(std::make_pair("element_type", textValue("float64")));
            ref.members.push_back(std::make_pair("layout", textValue("appendable-v3")));
            ref.members.push_back(std::make_pair("event_id", textValue(id)));
            std::vector<std::pair<std::string, JsonValue> > members;
            for(std::size_t j = 0; j < doc.members.size(); ++j)
                if(doc.members[j].first != "value" && doc.members[j].first != "structure")
                    members.push_back(doc.members[j]);
            members.push_back(std::make_pair("waveform", ref));
            doc.members.swap(members);
            std::string encoded; encodeJson(encoded, doc);
            metadata.push_back(encoded);
        }
        // HDF5 rows are committed (appendStream flushes) before their
        // references reach the metadata store.
        if(!metadata.empty() && (!metadata_ || !metadata_->write(metadata, error))) return false;
        return true;
    }

    std::string describe() const override
    {
        return "hybrid (HDF5 appendable-v3 " + config_.waveformFile + "; " +
               (metadata_ ? metadata_->describe() : std::string("no metadata store")) + ")";
    }

private:
    /** @brief Open (or create) the waveform file. */
    bool openFile(std::string& error)
    {
        if(file_ >= 0) return true;
        if(!ensureParent(config_.waveformFile, error)) return false;
        const bool exists = ::access(config_.waveformFile.c_str(), F_OK) == 0;
        H5E_BEGIN_TRY
        { file_ = exists ? H5Fopen(config_.waveformFile.c_str(), H5F_ACC_RDWR, H5P_DEFAULT) : H5Fcreate(config_.waveformFile.c_str(), H5F_ACC_EXCL, H5P_DEFAULT, H5P_DEFAULT); }
        H5E_END_TRY;
        if(file_ < 0) { error = "HDF5: cannot open/create " + config_.waveformFile; return false; }
        if(!ensureGroup(file_, "/waveforms", error)) return false;
        return true;
    }
    /** @brief Flush and close the waveform file. */
    void closeFile()
    {
        streams_.clear();
        if(file_ >= 0) { H5Fflush(file_, H5F_SCOPE_GLOBAL); H5Fclose(file_); file_ = -1; }
    }
    /**
     * @brief Index only the newest kRecentIds rows: enough to recognise a spool
     *        replay.
     */
    bool indexExisting(Stream& s, std::string& error)
    {
        if(s.rows == 0) return true;
        const hsize_t first = s.rows > kRecentIds ? s.rows - kRecentIds : 0;
        hsize_t start[1] = {first}, count[1] = {s.rows - first};
        H5Handle type(H5Tcopy(H5T_C_S1), H5Tclose);
        H5Handle space(H5Dget_space(s.eventIds), H5Sclose);
        H5Handle memSpace(H5Screate_simple(1, count, 0), H5Sclose);
        std::vector<char> ids(static_cast<std::size_t>(count[0]) * 17, 0);
        if(!type.valid() || H5Tset_size(type, 17) < 0 || !space.valid() || !memSpace.valid() ||
           H5Sselect_hyperslab(space, H5S_SELECT_SET, start, 0, count, 0) < 0 ||
           H5Dread(s.eventIds, type, memSpace, space, H5P_DEFAULT, ids.data()) < 0)
        { error = "HDF5: cannot read event-id index"; return false; }
        for(hsize_t i = 0; i < count[0]; ++i)
        {
            std::string id(&ids[static_cast<std::size_t>(i) * 17]);
            if(!id.empty()) rememberId(s, id, first + i);
        }
        return true;
    }

    StorageConfig config_;
    std::unique_ptr<Storage> metadata_;
    hid_t file_;
    std::map<std::string, std::unique_ptr<Stream> > streams_;
};


// ---- Reading (hybrid archive) -------------------------------------------------------
/**
 * @brief The waveform rows of a hybrid archive, for the retrieval CLI and the
 *        MASAR service.
 *
 * The file is opened read-only for each query. Rows count only up to the first
 * uncommitted one (the writer's recovery rule).
 *
 * A file the archiver is writing is locked by HDF5 1.10+ against other
 * processes: set HDF5_USE_FILE_LOCKING=FALSE for the reader (rows are
 * committed with flushes, but this is not HDF5 SWMR: a read during a write
 * can fail; it is then reported, not guessed). A database backend for
 * waveforms (PostgreSQL, Redis, MongoDB) has no such limit.
 */
std::string decodePath(const std::string& value)
{
    std::string out;
    for(std::size_t i = 0; i < value.size(); ++i)
    {
        if(value[i] == '%' && i + 2 < value.size())
        {
            out += static_cast<char>(std::strtol(value.substr(i + 1, 2).c_str(), 0, 16));
            i += 2;
        }
        else
            out += value[i];
    }
    return out;
}

/** @brief Read access to the HDF5 file for the retrieval side. */
class WaveformFile
{
public:
    /** @brief A reader of the waveform file at `path` (opened on use). */
    explicit WaveformFile(const std::string& path) : path_(path), file_(-1) {}
    /** @brief Closes the file. */
    ~WaveformFile() { if(file_ >= 0) H5Fclose(file_); }

    /** @brief False with `error` if the file exists but cannot be opened. */
    bool open(std::string& error)
    {
        if(::access(path_.c_str(), F_OK) != 0)
            return true;                                  // no waveforms yet
        H5E_BEGIN_TRY { file_ = H5Fopen(path_.c_str(), H5F_ACC_RDONLY, H5P_DEFAULT); } H5E_END_TRY;
        if(file_ < 0)
        {
            error = "HDF5: cannot open " + path_ + " for reading (if the archiver is writing it, set "
                    "HDF5_USE_FILE_LOCKING=FALSE for this program)";
            return false;
        }
        return true;
    }

    /** @brief The names inside HDF5 group `group`. */
    std::vector<std::string> children(const std::string& group)
    {
        std::vector<std::string> out;
        if(file_ < 0 || linkExists(file_, group) <= 0)
            return out;
        for(hsize_t i = 0;; ++i)
        {
            char name[512];
            ssize_t n = -1;
            H5E_BEGIN_TRY { n = H5Lget_name_by_idx(file_, group.c_str(), H5_INDEX_NAME, H5_ITER_INC, i, name, sizeof name, H5P_DEFAULT); } H5E_END_TRY;
            if(n < 0)
                break;
            out.push_back(name);
        }
        return out;
    }

    /** @brief The PVs that have waveforms. */
    std::vector<std::string> pvs()
    {
        std::vector<std::string> out;
        const std::vector<std::string> names = children("/waveforms");
        for(std::size_t i = 0; i < names.size(); ++i)
            out.push_back(decodePath(names[i]));
        return out;
    }

    /** @brief Committed rows of one PV: (time, group, row). */
    struct Row { int64_t time; std::string group; hsize_t row; };
    /** @brief Every stored row of PV `pv` (all lengths), in time order. */
    bool rows(const std::string& pv, std::vector<Row>& out, std::string& error)
    {
        const std::string base = "/waveforms/" + encodePath(pv);
        const std::vector<std::string> lengths = children(base);
        for(std::size_t g = 0; g < lengths.size(); ++g)
        {
            const std::string group = base + "/" + lengths[g];
            std::vector<int64_t> times;
            std::vector<uint8_t> commit;
            if(!read1D(group + "/timestamp_ns", H5T_NATIVE_INT64, times, error) ||
               !read1D(group + "/commit", H5T_NATIVE_UINT8, commit, error))
                return false;
            const std::size_t n = std::min(times.size(), commit.size());
            for(std::size_t i = 0; i < n && commit[i] == 1; ++i)
            {
                Row r = {times[i], group, static_cast<hsize_t>(i)};
                out.push_back(r);
            }
        }
        return true;
    }

    /** @brief The waveform sample at row `r` of PV `pv`. */
    bool sample(const std::string& pv, const Row& r, db::Sample& s, std::string& error)
    {
        H5Handle data(H5Dopen2(file_, (r.group + "/samples").c_str(), H5P_DEFAULT), H5Dclose);
        if(!data.valid())
        {
            error = "HDF5: no samples in " + r.group;
            return false;
        }
        H5Handle space(H5Dget_space(data), H5Sclose);
        hsize_t dims[2] = {0, 0};
        if(!space.valid() || H5Sget_simple_extent_ndims(space) != 2 || H5Sget_simple_extent_dims(space, dims, 0) < 0 ||
           r.row >= dims[0])
        {
            error = "HDF5: bad samples dataset in " + r.group;
            return false;
        }
        std::vector<double> values(static_cast<std::size_t>(dims[1]));
        hsize_t start[2] = {r.row, 0}, count[2] = {1, dims[1]};
        H5Handle mem(H5Screate_simple(2, count, 0), H5Sclose);
        if(!mem.valid() || H5Sselect_hyperslab(space, H5S_SELECT_SET, start, 0, count, 0) < 0 ||
           H5Dread(data, H5T_NATIVE_DOUBLE, mem, space, H5P_DEFAULT, values.data()) < 0)
        {
            error = "HDF5: cannot read row " + std::to_string(r.row) + " of " + r.group;
            return false;
        }
        uint32_t n = static_cast<uint32_t>(values.size());
        int16_t severity = -1, status = -1;
        uint8_t acquisition = 0;
        readOne(r.group + "/sample_count", H5T_NATIVE_UINT32, r.row, &n);
        readOne(r.group + "/alarm_severity", H5T_NATIVE_INT16, r.row, &severity);
        readOne(r.group + "/alarm_status", H5T_NATIVE_INT16, r.row, &status);
        readOne(r.group + "/acquisition", H5T_NATIVE_UINT8, r.row, &acquisition);
        if(n < values.size())
            values.resize(n);
        s = db::Sample();
        s.pv = pv;
        s.event = "value";
        s.acquisition = acquisition == 1 ? "scan" : "monitor";
        s.time = r.time;
        s.iocTime = true;
        s.receivedMs = r.time / 1000000;
        s.kind = db::Sample::NUMBER;
        s.array = true;
        s.numbers.swap(values);
        if(severity >= 0)
        {
            s.hasAlarm = true;
            s.severity = severity;
            s.status = status < 0 ? 0 : status;
        }
        std::string ref = "{\"file\":";
        db::jsonQuote(ref, path_);
        ref += ",\"group\":";
        db::jsonQuote(ref, r.group);
        ref += ",\"row\":" + std::to_string(r.row) + ",\"layout\":\"appendable-v3\"}";
        s.waveformRefJson = ref;
        return true;
    }

private:
    /** @brief A whole 1-D dataset. */
    template<class T> bool read1D(const std::string& path, hid_t type, std::vector<T>& out, std::string& error)
    {
        out.clear();
        H5Handle data(H5Dopen2(file_, path.c_str(), H5P_DEFAULT), H5Dclose);
        if(!data.valid())
        {
            error = "HDF5: missing dataset " + path;
            return false;
        }
        H5Handle space(H5Dget_space(data), H5Sclose);
        hsize_t dims[1] = {0};
        if(!space.valid() || H5Sget_simple_extent_dims(space, dims, 0) < 0)
        {
            error = "HDF5: bad dataset " + path;
            return false;
        }
        out.resize(static_cast<std::size_t>(dims[0]));
        if(dims[0] > 0 && H5Dread(data, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, out.data()) < 0)
        {
            error = "HDF5: cannot read " + path;
            return false;
        }
        return true;
    }

    /**
     * @brief One element of a 1-D dataset.
     *
     * @return false when it does not exist
     */
    bool readOne(const std::string& path, hid_t type, hsize_t row, void* value)
    {
        if(linkExists(file_, path) <= 0)
            return false;
        H5Handle data(H5Dopen2(file_, path.c_str(), H5P_DEFAULT), H5Dclose);
        H5Handle space(data.valid() ? H5Dget_space(data) : -1, H5Sclose);
        hsize_t start[1] = {row}, count[1] = {1};
        H5Handle mem(H5Screate_simple(1, count, 0), H5Sclose);
        return data.valid() && space.valid() && mem.valid() &&
               H5Sselect_hyperslab(space, H5S_SELECT_SET, start, 0, count, 0) >= 0 &&
               H5Dread(data, type, mem, space, H5P_DEFAULT, value) >= 0;
    }

    std::string path_;
    hid_t file_;
};

/**
 * @brief Reading hybrid storage: history and latest from the metadata store,
 *        with the waveform rows from HDF5 merged in by time.
 */
class HybridReader : public db::IArchiveStore
{
public:
    /**
     * @brief Reads waveforms from the HDF5 file and everything else from
     *        `metadata`.
     */
    HybridReader(const StorageConfig& c, std::unique_ptr<db::IArchiveStore> metadata)
        : file_(c.waveformFile), metadata_(std::move(metadata)) {}

    std::string describe() const override
    {
        return "hybrid (HDF5 " + file_ + "; " + metadata_->describe() + ")";
    }

    bool write(const std::vector<db::Sample>&, std::string& error) override
    {
        error = "hybrid archive reader: write through the archiver (paras-archiver)";
        return false;
    }

    bool listPVs(std::vector<std::string>& pvs, std::string& error) override
    {
        if(!metadata_->listPVs(pvs, error))
            return false;
        WaveformFile f(file_);
        if(!f.open(error))
            return false;
        std::set<std::string> all(pvs.begin(), pvs.end());
        const std::vector<std::string> w = f.pvs();
        all.insert(w.begin(), w.end());
        pvs.assign(all.begin(), all.end());
        return true;
    }

    bool history(const db::HistoryQuery& q, std::vector<db::Sample>& out, std::string& error) override
    {
        std::vector<db::Sample> meta;
        db::HistoryQuery mq = q;
        mq.limit = 0;
        if(!metadata_->history(mq, meta, error))
            return false;
        WaveformFile f(file_);
        std::vector<WaveformFile::Row> rows;
        if(!f.open(error) || !f.rows(q.pv, rows, error))
            return false;
        out.clear();
        for(std::size_t i = 0; i < meta.size(); ++i)
            if(meta[i].waveformRefJson.empty())           // references: the HDF5 row is read instead
                out.push_back(meta[i]);
        std::sort(rows.begin(), rows.end(),
                  [](const WaveformFile::Row& a, const WaveformFile::Row& b) { return a.time < b.time; });
        for(std::size_t i = 0; i < rows.size(); ++i)
        {
            if(rows[i].time < q.start || rows[i].time > q.end)
                continue;
            if(q.limit > 0 && out.size() >= q.limit * 2 + 16)
                break;
            db::Sample s;
            if(!f.sample(q.pv, rows[i], s, error))
                return false;
            out.push_back(s);
        }
        std::stable_sort(out.begin(), out.end(), [](const db::Sample& a, const db::Sample& b) { return a.time < b.time; });
        db::removeDuplicates(out);
        if(q.limit > 0 && out.size() > q.limit)
            out.resize(q.limit);
        return true;
    }

    bool latest(const std::string& pv, db::TimeNs at, db::Sample& out, bool& found, std::string& error) override
    {
        if(!metadata_->latest(pv, at, out, found, error))
            return false;
        if(found && !out.waveformRefJson.empty())
            found = false;                                // only a reference: read the row below
        WaveformFile f(file_);
        std::vector<WaveformFile::Row> rows;
        if(!f.open(error) || !f.rows(pv, rows, error))
            return false;
        const WaveformFile::Row* best = 0;
        for(std::size_t i = 0; i < rows.size(); ++i)
            if(rows[i].time <= at && (best == 0 || rows[i].time >= best->time))
                best = &rows[i];
        if(best != 0 && (!found || best->time >= out.time))
        {
            if(!f.sample(pv, *best, out, error))
                return false;
            found = true;
        }
        return true;
    }

    bool saveSnapshot(const db::Snapshot& s, std::string& id, std::string& error) override
    {
        return metadata_->saveSnapshot(s, id, error);
    }
    bool listSnapshots(const std::string& name, std::vector<db::SnapshotInfo>& out, std::string& error) override
    {
        return metadata_->listSnapshots(name, out, error);
    }
    bool loadSnapshot(const std::string& id, db::Snapshot& out, bool& found, std::string& error) override
    {
        return metadata_->loadSnapshot(id, out, found, error);
    }

private:
    std::string file_;
    std::unique_ptr<db::IArchiveStore> metadata_;
};

} // namespace

/** @brief True: this build has HDF5. */
bool hdf5Available() { return true; }

std::unique_ptr<db::IArchiveStore> makeHybridReader(const StorageConfig& config,
                                                   std::unique_ptr<db::IArchiveStore> metadata, std::string& error)
{
    if(config.waveformFile.empty()) { error = "storage.waveform_file must not be empty"; return std::unique_ptr<db::IArchiveStore>(); }
    if(!metadata) { error = "hybrid archive needs a metadata store"; return std::unique_ptr<db::IArchiveStore>(); }
    return std::unique_ptr<db::IArchiveStore>(new HybridReader(config, std::move(metadata)));
}

std::unique_ptr<Storage> makeHybridStorage(const StorageConfig& config, std::string& error)
{
    if(config.waveformFile.empty()) { error = "storage.waveform_file must not be empty"; return std::unique_ptr<Storage>(); }
    std::unique_ptr<Storage> metadata = makeDBStorage(db::createStore(storeConfig(config, config.metadata), error));
    if(!metadata) return std::unique_ptr<Storage>();
    return makeHybridStorageWith(config, std::move(metadata), error);
}

std::unique_ptr<Storage> makeHybridStorageWith(const StorageConfig& config, std::unique_ptr<Storage> metadata,
                                               std::string& error)
{
    if(config.waveformFile.empty()) { error = "storage.waveform_file must not be empty"; return std::unique_ptr<Storage>(); }
    if(!metadata) { error = "hybrid storage needs a metadata store"; return std::unique_ptr<Storage>(); }
    return std::unique_ptr<Storage>(new HybridStorage(config, std::move(metadata)));
}

#else

/** @brief False: this build has no HDF5. */
bool hdf5Available() { return false; }
std::unique_ptr<db::IArchiveStore> makeHybridReader(const StorageConfig&, std::unique_ptr<db::IArchiveStore>,
                                                   std::string& error)
{
    error = "this program was built without HDF5: the waveforms of a hybrid archive cannot be read";
    return std::unique_ptr<db::IArchiveStore>();
}
std::unique_ptr<Storage> makeHybridStorage(const StorageConfig&, std::string& error)
{
    error = "this paras-archiver was built without HDF5; install the HDF5 development library and rebuild";
    return std::unique_ptr<Storage>();
}
std::unique_ptr<Storage> makeHybridStorageWith(const StorageConfig& config, std::unique_ptr<Storage>,
                                               std::string& error)
{
    return makeHybridStorage(config, error);
}

#endif

} // namespace archiver
} // namespace paras
