// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ArchiverHDF5Test.cpp
 * @brief Hybrid storage (HDF5 waveforms + metadata documents) without MongoDB:
 *        daily JSON-lines file storage stands in for the metadata store.
 *
 *     ArchiverHDF5Test \<scratch directory>
 *
 * Runs twice: split storage (default: no waveform document in the metadata)
 * and storage.waveform_references. Checks: waveform rows, their contents and
 * alarm columns, the reference document (no sample array, no "structure"),
 * scalars and events unchanged,
 * monitor/scan acquisition, a new stream per length, spool replay after a
 * restart appends nothing twice, and recovery of an uncommitted row.
 */
#include "Archiver.h"
#include "Json.h"

#include <hdf5.h>

#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <string>
#include <vector>

using namespace paras;
using namespace paras::archiver;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::fflush(stdout); } } while(0)

/** @brief Every document of the JSON-lines files in `dir`. */
static std::vector<JsonValue> readDocuments(const std::string& dir)
{
    std::vector<JsonValue> out;
    DIR* d = opendir(dir.c_str());
    if(!d) return out;
    while(dirent* e = readdir(d))
    {
        const std::string name = e->d_name;
        if(name.size() < 6 || name.substr(name.size() - 6) != ".jsonl") continue;
        std::ifstream in((dir + "/" + name).c_str());
        std::string line, err;
        while(std::getline(in, line))
        {
            JsonValue v;
            if(parseJson(line, v, err)) out.push_back(v);
        }
    }
    closedir(d);
    return out;
}

/** @brief The number of rows of a dataset. */
static hsize_t rowsOf(const std::string& file, const std::string& dataset)
{
    hsize_t dims[2] = {0, 0};
    hid_t f = H5Fopen(file.c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
    if(f < 0) return 9999;
    hid_t d = H5Dopen2(f, dataset.c_str(), H5P_DEFAULT);
    if(d >= 0)
    {
        hid_t s = H5Dget_space(d);
        H5Sget_simple_extent_dims(s, dims, 0);
        H5Sclose(s);
        H5Dclose(d);
    }
    H5Fclose(f);
    return dims[0];
}

/** @brief One row of a 2-D dataset. */
static std::vector<double> rowOf(const std::string& file, const std::string& dataset, hsize_t row, hsize_t points)
{
    std::vector<double> out(points, -1.0);
    hid_t f = H5Fopen(file.c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
    hid_t d = H5Dopen2(f, dataset.c_str(), H5P_DEFAULT);
    hid_t s = H5Dget_space(d);
    hsize_t start[2] = {row, 0}, count[2] = {1, points};
    hid_t m = H5Screate_simple(2, count, 0);
    H5Sselect_hyperslab(s, H5S_SELECT_SET, start, 0, count, 0);
    H5Dread(d, H5T_NATIVE_DOUBLE, m, s, H5P_DEFAULT, out.data());
    H5Sclose(m); H5Sclose(s); H5Dclose(d); H5Fclose(f);
    return out;
}

/** @brief A whole 8-bit column. */
static std::vector<uint8_t> column8(const std::string& file, const std::string& dataset)
{
    const hsize_t n = rowsOf(file, dataset);
    std::vector<uint8_t> out(static_cast<std::size_t>(n), 255);
    hid_t f = H5Fopen(file.c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
    hid_t d = H5Dopen2(f, dataset.c_str(), H5P_DEFAULT);
    if(n) H5Dread(d, H5T_NATIVE_UINT8, H5S_ALL, H5S_ALL, H5P_DEFAULT, out.data());
    H5Dclose(d); H5Fclose(f);
    return out;
}

/** @brief A whole 16-bit column. */
static std::vector<int16_t> column16(const std::string& file, const std::string& dataset)
{
    const hsize_t n = rowsOf(file, dataset);
    std::vector<int16_t> out(static_cast<std::size_t>(n), 999);
    hid_t f = H5Fopen(file.c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
    hid_t d = H5Dopen2(f, dataset.c_str(), H5P_DEFAULT);
    if(n) H5Dread(d, H5T_NATIVE_INT16, H5S_ALL, H5S_ALL, H5P_DEFAULT, out.data());
    H5Dclose(d); H5Fclose(f);
    return out;
}

/** @brief A stream written before 2.17.2 had no alarm columns. */
static void dropAlarmColumns(const std::string& file, const std::string& group)
{
    hid_t f = H5Fopen(file.c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
    H5Ldelete(f, (group + "/alarm_severity").c_str(), H5P_DEFAULT);
    H5Ldelete(f, (group + "/alarm_status").c_str(), H5P_DEFAULT);
    H5Fclose(f);
}

/**
 * @brief A crash between "row written" and "row committed": extend every
 *        dataset of the stream by one row and leave its commit marker at 0.
 */
static void appendUncommittedRow(const std::string& file, const std::string& group, hsize_t points)
{
    hid_t f = H5Fopen(file.c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
    const char* oneD[] = {"timestamp_ns", "sample_count", "sequence", "acquisition", "event_id",
                          "alarm_severity", "alarm_status", "commit"};
    hsize_t rows = rowsOf(file, group + "/commit");
    for(int i = 0; i < 8; ++i)
    {
        hid_t d = H5Dopen2(f, (group + "/" + oneD[i]).c_str(), H5P_DEFAULT);
        hsize_t dims[1] = {rows + 1};
        H5Dset_extent(d, dims);
        H5Dclose(d);
    }
    hid_t d = H5Dopen2(f, (group + "/samples").c_str(), H5P_DEFAULT);
    hsize_t dims[2] = {rows + 1, points};
    H5Dset_extent(d, dims);
    H5Dclose(d);
    H5Fclose(f);
}

/** @brief A hybrid storage with the metadata in files in `meta`. */
static std::unique_ptr<Storage> open(const StorageConfig& sc, const std::string& meta)
{
    std::string error;
    std::unique_ptr<Storage> s = makeHybridStorageWith(sc, makeFileStorage(meta), error);
    if(!s) std::printf("hybrid storage: %s\n", error.c_str());
    return s;
}

/** @brief The HDF5 test in `dir`, with or without waveform references. */
static void run(const std::string& dir, bool references)
{
    if(std::system(("rm -rf '" + dir + "' && mkdir -p '" + dir + "'").c_str()) != 0) { CHECK(false); return; }

    Config config;
    config.name = "hdf5-test";
    StorageConfig sc;
    sc.type = "hybrid";
    sc.waveformFile = dir + "/h5/waveforms.h5";       // parent directory created on demand
    sc.waveformReferences = references;
    const std::size_t perBatch = references ? 5 : 2;  // without references: scalar + event only
    const std::string meta = dir + "/meta";

    PVConfig wf; wf.name = "BPM:01:WAVEFORM"; wf.protocol = "pva"; wf.mode = "both";
    PVConfig sc1; sc1.name = "XP:AO"; sc1.protocol = "ca";

    client::Data w1; w1.value = client::Value(std::vector<double>{1.0, 2.0, 3.0});
    w1.alarm.severity = 2; w1.alarm.status = 3; w1.alarm.message = "HIHI";
    client::Data w2; w2.value = client::Value(std::vector<double>{4.0, 5.0, 6.0});
    client::Data w3; w3.value = client::Value(std::vector<double>{7.0, 8.0, 9.0, 10.0});
    client::Data s1; s1.value = client::Value(42.5);

    std::vector<std::string> batch;
    batch.push_back(makeDocument(config, wf, "connected", 0, 1794400000.0));
    batch.push_back(makeDocument(config, wf, "value", &w1, 1794400000.1, "monitor"));
    batch.push_back(makeDocument(config, sc1, "value", &s1, 1794400000.2, "monitor"));
    batch.push_back(makeDocument(config, wf, "value", &w2, 1794400000.3, "scan"));
    batch.push_back(makeDocument(config, wf, "value", &w3, 1794400000.4, "monitor"));

    const std::string g3 = "/waveforms/BPM%3A01%3AWAVEFORM/length_3";
    const std::string g4 = "/waveforms/BPM%3A01%3AWAVEFORM/length_4";
    std::string error;
    {
        std::unique_ptr<Storage> s = open(sc, meta);
        CHECK(s && s->describe().find("hybrid") != std::string::npos);
        CHECK(s && s->write(batch, error));
    }
    CHECK(rowsOf(sc.waveformFile, g3 + "/samples") == 2);
    CHECK(rowsOf(sc.waveformFile, g4 + "/samples") == 1);
    CHECK(rowOf(sc.waveformFile, g3 + "/samples", 1, 3) == (std::vector<double>{4.0, 5.0, 6.0}));
    CHECK(rowOf(sc.waveformFile, g4 + "/samples", 0, 4) == (std::vector<double>{7.0, 8.0, 9.0, 10.0}));
    CHECK(column8(sc.waveformFile, g3 + "/acquisition") == (std::vector<uint8_t>{0, 1}));
    CHECK(column8(sc.waveformFile, g3 + "/commit") == (std::vector<uint8_t>{1, 1}));
    CHECK(column16(sc.waveformFile, g3 + "/alarm_severity") == (std::vector<int16_t>{2, 0}));   // w1 MAJOR
    CHECK(column16(sc.waveformFile, g3 + "/alarm_status") == (std::vector<int16_t>{3, 0}));     // w1 HIHI

    std::vector<JsonValue> docs = readDocuments(meta);
    CHECK(docs.size() == perBatch);
    int refs = 0, scalars = 0, events = 0;
    for(std::size_t i = 0; i < docs.size(); ++i)
    {
        const JsonValue& d = docs[i];
        const JsonValue* ref = d.get("waveform");
        if(ref)
        {
            ++refs;
            CHECK(!d.get("value") && !d.get("structure"));
            CHECK(ref->get("file") && ref->get("file")->text == sc.waveformFile);
            CHECK(ref->get("layout") && ref->get("layout")->text == "appendable-v3");
            CHECK(ref->get("element_type") && ref->get("element_type")->text == "float64");
            CHECK(ref->get("event_id") && ref->get("event_id")->text.size() == 16);
            const double row = ref->get("row") ? ref->get("row")->number : -1;
            const double points = ref->get("points") ? ref->get("points")->number : -1;
            if(points == 3 && row == 0)          // w1: the alarm stays in the metadata
                CHECK(d.get("severity") && d.get("severity")->number == 2 &&
                      d.get("acquisition") && d.get("acquisition")->text == "monitor");
            else if(points == 3)
                CHECK(row == 1 && d.get("acquisition")->text == "scan");
            else
                CHECK(points == 4 && row == 0 && ref->get("group")->text == g4);
        }
        else if(d.get("event") && d.get("event")->text == "value")
        {
            ++scalars;
            CHECK(d.get("value") && d.get("value")->number == 42.5);
        }
        else
            ++events;
    }
    CHECK(refs == (references ? 3 : 0) && scalars == 1 && events == 1);
    for(std::size_t i = 0; i < docs.size(); ++i)          // never a sample array in the metadata
        CHECK(!(docs[i].get("value") && docs[i].get("value")->type == JsonValue::ARRAY));

    // Restart and replay the same batch (as from the spool after a MongoDB
    // outage): no HDF5 row is appended again; references point at the old rows.
    {
        std::unique_ptr<Storage> s = open(sc, meta);
        CHECK(s && s->write(batch, error));
    }
    CHECK(rowsOf(sc.waveformFile, g3 + "/samples") == 2);
    CHECK(rowsOf(sc.waveformFile, g4 + "/samples") == 1);
    docs = readDocuments(meta);
    CHECK(docs.size() == 2 * perBatch);
    for(std::size_t i = perBatch; i < docs.size(); ++i)
        if(docs[i].get("waveform") && docs[i].get("waveform")->get("points")->number == 4)
            CHECK(docs[i].get("waveform")->get("row")->number == 0);

    // An uncommitted row left by a crash is dropped on the next open.
    appendUncommittedRow(sc.waveformFile, g3, 3);
    CHECK(rowsOf(sc.waveformFile, g3 + "/samples") == 3);
    {
        std::unique_ptr<Storage> s = open(sc, meta);
        client::Data w4; w4.value = client::Value(std::vector<double>{0.5, 0.25, 0.125});
        std::vector<std::string> next(1, makeDocument(config, wf, "value", &w4, 1794400001.0, "monitor"));
        CHECK(s && s->write(next, error));
    }
    CHECK(rowsOf(sc.waveformFile, g3 + "/samples") == 3);
    CHECK(rowOf(sc.waveformFile, g3 + "/samples", 2, 3) == (std::vector<double>{0.5, 0.25, 0.125}));
    CHECK(column8(sc.waveformFile, g3 + "/commit") == (std::vector<uint8_t>{1, 1, 1}));

    // A stream from before the alarm columns: they are added on open, the old
    // rows marked -1, and new rows carry the alarm again.
    dropAlarmColumns(sc.waveformFile, g4);
    {
        std::unique_ptr<Storage> s = open(sc, meta);
        client::Data w5; w5.value = client::Value(std::vector<double>{1, 2, 3, 4});
        w5.alarm.severity = 1; w5.alarm.status = 4;
        std::vector<std::string> next(1, makeDocument(config, wf, "value", &w5, 1794400001.5, "monitor"));
        CHECK(s && s->write(next, error));
    }
    CHECK(column16(sc.waveformFile, g4 + "/alarm_severity") == (std::vector<int16_t>{-1, 1}));
    CHECK(column16(sc.waveformFile, g4 + "/alarm_status") == (std::vector<int16_t>{-1, 4}));
    CHECK(column8(sc.waveformFile, g4 + "/commit") == (std::vector<uint8_t>{1, 1}));

    // A one-element array is not a waveform snapshot: it stays in the metadata.
    {
        std::unique_ptr<Storage> s = open(sc, meta);
        client::Data one; one.value = client::Value(std::vector<double>{3.5});
        std::vector<std::string> next(1, makeDocument(config, wf, "value", &one, 1794400002.0, "monitor"));
        CHECK(s && s->write(next, error));
    }
    docs = readDocuments(meta);
    const std::size_t extra = references ? 3 : 1;          // w4, w5 references + the one-element array
    CHECK(docs.size() == 2 * perBatch + extra && !docs.back().get("waveform") && docs.back().get("value"));
}

int main(int argc, char** argv)
{
    if(argc < 2) { std::fprintf(stderr, "usage: ArchiverHDF5Test <scratch directory>\n"); return 2; }
    CHECK(hdf5Available());
    run(std::string(argv[1]) + "/split", false);
    run(std::string(argv[1]) + "/references", true);
    if(failures == 0)
        std::printf("ArchiverHDF5Test: PASS (split storage and waveform_references; rows, contents, alarm columns, "
                    "scalars and events unchanged, monitor/scan, stream per length, replay after restart, "
                    "uncommitted-row recovery, alarm columns added to an older stream)\n");
    return failures == 0 ? 0 : 1;
}
