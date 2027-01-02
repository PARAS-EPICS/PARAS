// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file llrfconfig.cpp
 * @brief Implementation of llrfconfig.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "llrfconfig.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QPair>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QTextStream>

namespace {

/** @brief `line` without its # comment, trimmed. */
QString stripComment(const QString &line)
{
    const int hash = line.indexOf('#');
    return (hash >= 0 ? line.left(hash) : line).trimmed();
}

/** @brief `text` split at `sep`, each part trimmed. */
QStringList splitTrim(const QString &text, QChar sep)
{
    QStringList out;
    for (const QString &part : text.split(sep))
        out << part.trimmed();
    return out;
}

} // namespace

#ifndef LLRFCONTROL_CONFIG_KEY
#define LLRFCONTROL_CONFIG_KEY "PARAS LlrfControl configuration"
#endif

namespace {

const QByteArray kMagic("PARASCFG");
const char kVersion = 1;

/**
 * @brief `size` bytes of SHA-256 counter-mode keystream from the built-in key
 *        and `nonce`.
 */
QByteArray keystream(const QByteArray &nonce, int size)
{
    QByteArray out;
    const QByteArray key(LLRFCONTROL_CONFIG_KEY);
    for (quint32 block = 0; out.size() < size; ++block) {
        QByteArray counter(4, '\0');
        for (int i = 0; i < 4; ++i) counter[i] = char((block >> (8 * i)) & 0xff);
        out += QCryptographicHash::hash(key + nonce + counter, QCryptographicHash::Sha256);
    }
    out.truncate(size);
    return out;
}

QByteArray checksum(const QByteArray &plain)
{
    const QByteArray key(LLRFCONTROL_CONFIG_KEY);
    return QCryptographicHash::hash(key + plain + key, QCryptographicHash::Sha256);
}

/**
 * @brief `data` XORed with the keystream: obscures a .bin configuration (not
 *        encryption: the key is in the program).
 */
QByteArray scramble(const QByteArray &data, const QByteArray &nonce)
{
    const QByteArray ks = keystream(nonce, data.size());
    QByteArray out(data);
    for (int i = 0; i < out.size(); ++i) out[i] = char(out[i] ^ ks[i]);
    return out;
}

} // namespace

/**
 * @brief The lines of configuration file `file`, from the disk or from the
 *        loaded .bin bundle.
 *
 * @return false with `error`
 */
bool LlrfConfig::readLines(const QString &file, QStringList *lines, QString *error)
{
    if (!m_bundle.isEmpty()) {
        const QString name = QFileInfo(file).fileName();
        if (!m_bundle.contains(name)) {
            *error = QString("%1 is not in the configuration file").arg(name);
            return false;
        }
        QString text = QString::fromUtf8(m_bundle.value(name));
        text.replace("\r\n", "\n");
        *lines = text.split('\n');
        return true;
    }
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        *error = QString("cannot read %1").arg(file);
        return false;
    }
    QTextStream in(&f);
    while (!in.atEnd())
        *lines << in.readLine();
    m_files << file;
    return true;
}

bool LlrfConfig::load(const QString &path, QString *error, bool binaryOnly)
{
    QFileInfo info(path);
    QString file = path;
    if (info.isDir()) {
        const QDir d(path);
        const bool haveIni = QFileInfo(d.filePath("llrfcontrol.ini")).exists();
        file = (haveIni && !binaryOnly) ? d.filePath("llrfcontrol.ini") : d.filePath("llrfcontrol.bin");
    }
    if (!file.endsWith(".bin")) {
        if (binaryOnly) {
            *error = file + ": this program reads only the binary configuration (llrfcontrol.bin)";
            return false;
        }
        return loadText(file, error);
    }

    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        *error = QString("cannot read %1").arg(file)
                 + (binaryOnly ? QString(" (this program reads only the binary configuration;"
                                         " an engineer makes it with LlrfControl --pack)") : QString());
        return false;
    }
    const QByteArray all = f.readAll();
    if (all.size() < 8 + 1 + 16 + 32 || !all.startsWith(kMagic) || all[8] != kVersion) {
        *error = file + ": not an LlrfControl configuration file";
        return false;
    }
    const QByteArray nonce = all.mid(9, 16), sum = all.mid(25, 32);
    const QByteArray plain = scramble(all.mid(57), nonce);
    if (checksum(plain) != sum) {
        *error = file + ": the configuration is damaged, was edited, or was packed with another key";
        return false;
    }
    QDataStream in(qUncompress(plain));
    in.setVersion(QDataStream::Qt_5_0);
    QString main;
    in >> main >> m_bundle;
    if (in.status() != QDataStream::Ok || m_bundle.isEmpty()) {
        *error = file + ": unreadable configuration";
        return false;
    }
    return loadText(QFileInfo(file).absoluteDir().filePath(main), error);
}

bool LlrfConfig::pack(const QString &configPath, const QString &binFile, QString *error)
{
    LlrfConfig cfg;
    if (!cfg.load(configPath, error))
        return false;
    if (cfg.loadedFromBinary()) {
        *error = configPath + ": already binary";
        return false;
    }
    QMap<QString, QByteArray> files;
    for (const QString &p : cfg.m_files) {
        QFile f(p);
        if (!f.open(QIODevice::ReadOnly)) {
            *error = QString("cannot read %1").arg(p);
            return false;
        }
        files.insert(QFileInfo(p).fileName(), f.readAll());
    }
    QByteArray data;
    {
        QDataStream out(&data, QIODevice::WriteOnly);
        out.setVersion(QDataStream::Qt_5_0);
        out << QFileInfo(cfg.m_files.first()).fileName() << files;
    }
    const QByteArray plain = qCompress(data, 9);
    QByteArray nonce;
    for (int i = 0; i < 4; ++i) {
        const quint32 r = QRandomGenerator::global()->generate();
        nonce.append(reinterpret_cast<const char *>(&r), 4);
    }
    QFile out(binFile);
    if (!out.open(QIODevice::WriteOnly)) {
        *error = QString("cannot write %1").arg(binFile);
        return false;
    }
    out.write(kMagic);
    out.write(&kVersion, 1);
    out.write(nonce);
    out.write(checksum(plain));
    out.write(scramble(plain, nonce));
    return true;
}

/**
 * @brief Load the text configuration llrfcontrol.ini and the files it names.
 *
 * @return false with `error`
 */
bool LlrfConfig::loadText(const QString &ini, QString *error)
{
    const QDir dir = QFileInfo(ini).absoluteDir();
    QStringList lines;
    if (!readLines(ini, &lines, error))
        return false;

    QString section, tableFile = "llrf_table.csv";
    QList<QPair<QString, QString> > configureFiles;
    int n = 0;
    for (const QString &raw : lines) {
        ++n;
        const QString line = stripComment(raw);
        if (line.isEmpty())
            continue;
        if (line.startsWith('[') && line.endsWith(']')) {
            section = line.mid(1, line.size() - 2).trimmed().toLower();
            continue;
        }
        const int eq = line.indexOf('=');
        if (eq <= 0) {
            *error = QString("%1:%2: expected key = value").arg(ini).arg(n);
            return false;
        }
        const QString key = line.left(eq).trimmed(), value = line.mid(eq + 1).trimmed();
        if (section == "window") {
            if (key == "title") title = value;
            else if (key == "protocol") protocol = value;
        } else if (section == "cavities") {
            const QStringList p = splitTrim(value, '|');
            if (p.size() != 2) {
                *error = QString("%1:%2: cavity: KEY = title | prefix").arg(ini).arg(n);
                return false;
            }
            cavities << LlrfCavity{key, p[0], p[1]};
        } else if (section == "table") {
            if (key == "file") tableFile = value;
        } else if (section == "configure") {
            configureFiles << qMakePair(key, value);
        } else if (section == "sliders") {
            const QStringList p = splitTrim(value, '|');
            if (key == "windows") { sliderWindows = qMax(1, value.toInt()); continue; }
            if (key == "follow_selection") { sliderFollow = value == "yes" || value == "1"; continue; }
            if (key == "range") {
                sliderMin = p.value(0).toDouble();
                sliderMax = p.value(1).toDouble();
                continue;
            }
            LlrfSlider s;
            s.signal = key;
            s.label = p.value(0, key);
            s.process = p.value(1);
            if (p.size() > 2 && p[2].toDouble() > 0) s.step = p[2].toDouble();
            if (p.size() > 3 && !p[3].isEmpty()) s.major = p[3].toDouble();
            if (p.size() > 4 && !p[4].isEmpty()) s.minor = p[4].toDouble();
            sliders << s;
        } else if (section == "plots") {
            if (key == "time_step") timeStep = value;
            else if (key.startsWith("reference.")) references.insert(key.mid(10), value);
            else if (key.startsWith("source.")) sources.insert(key.mid(7), value);
            else plots << LlrfPlot{key, value};
        } else if (section == "pvmap") {
            pvmap.insert(key, value);
        }
    }
    if (cavities.isEmpty()) {
        *error = ini + ": no [cavities]";
        return false;
    }

    auto inDir = [&](const QString &f) { return QDir::isAbsolutePath(f) ? f : dir.filePath(f); };
    if (!loadRows(inDir(tableFile), &rows, error))
        return false;
    for (const auto &cf : configureFiles) {
        LlrfConfigureTable t;
        t.title = cf.first;
        if (!loadRows(inDir(cf.second), &t.rows, error))
            return false;
        configure << t;
    }
    return true;
}

/**
 * @brief The table rows of the CSV file `csv`.
 *
 * @return false with `error`
 */
bool LlrfConfig::loadRows(const QString &csv, QList<LlrfRow> *rows, QString *error)
{
    QStringList lines;
    if (!readLines(csv, &lines, error))
        return false;
    int n = 0;
    for (const QString &raw : lines) {
        ++n;
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        const QStringList p = splitTrim(line, ',');
        if (p.size() < 4) {
            *error = QString("%1:%2: section, label, signal, kind[, units, options]").arg(csv).arg(n);
            return false;
        }
        static const QStringList kinds = {"value", "set", "toggle", "led", "menu", "button"};
        if (!kinds.contains(p[3])) {
            *error = QString("%1:%2: unknown kind '%3'").arg(csv).arg(n).arg(p[3]);
            return false;
        }
        *rows << LlrfRow{p[0], p[1], p[2], p[3], p.value(4), p.value(5)};
    }
    return true;
}

bool LlrfRow::flag(const QString &name) const
{
    for (const QString &o : options.split(' '))
        if (o == name) return true;
    return false;
}

QString LlrfRow::option(const QString &name) const
{
    for (const QString &o : options.split(' '))
        if (o.startsWith(name + "=")) return o.mid(name.size() + 1);
    return QString();
}

QString LlrfRow::readback() const
{
    if (flag("rbv")) return signal + "_RBV";
    return option("rbv");
}

/**
 * @brief The PV of `signal` for cavity `cavity` (its prefix plus the signal).
 */
QString LlrfConfig::pvName(int cavity, const QString &signal) const
{
    const LlrfCavity &c = cavities.at(cavity);
    QString name = pvmap.value(c.key + "." + signal, c.prefix + signal);
    if (!name.contains("://") && !protocol.isEmpty())
        name = protocol + "://" + name;
    return name;
}

QStringList LlrfConfig::allPVs() const
{
    QStringList out;
    for (int c = 0; c < cavities.size(); ++c) {
        auto add = [&](const QString &signal) {
            const QString pv = pvName(c, signal);
            if (!out.contains(pv)) out << pv;
        };
        QList<LlrfRow> all = rows;
        for (const LlrfConfigureTable &t : configure) all += t.rows;
        for (const LlrfRow &r : all) {
            add(r.signal);
            if (!r.readback().isEmpty()) add(r.readback());
        }
        for (const LlrfSlider &s : sliders) {
            add(s.signal);
            if (!s.process.isEmpty()) add(s.process);
        }
        for (const LlrfPlot &p : plots) add(p.signal);
        for (const QString &s : sources) add(s);
        if (!timeStep.isEmpty()) add(timeStep);
        for (const QString &r : references) add(r);
    }
    return out;
}
