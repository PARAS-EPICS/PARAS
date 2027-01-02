/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file qtstub_all.h
 * @brief Qt stand-in for compile checks only (make check-masar-viewer):
 *        declares the subset of Qt 5.15 / Qt 6 that ParasArchiveClient and the
 *        MasarViewer use, with the real signatures, so the code is checked by
 *        the compiler on hosts without Qt.
 *
 * Nothing here is implemented or linked. Build the viewer for real with qmake
 * against Qt.
 */
#pragma once
#include <cstdint>
#include <functional>
#include <type_traits>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#define Q_OBJECT
#define Q_INVOKABLE
#define signals public
#define slots
#define emit
#define QStringLiteral(s) QString(s)

typedef long long qint64;
class QObject; class QWidget; class QString; class QVariant; class QByteArray;

namespace Qt {
/** @brief Qt stub: GlobalColor. */
enum GlobalColor { black, white, red, darkGreen };
/** @brief Qt stub: Orientation. */
enum Orientation { Horizontal = 1, Vertical = 2 };
/** @brief Qt stub: ItemDataRole. */
enum ItemDataRole { DisplayRole = 0, UserRole = 0x0100 };
/** @brief Qt stub: ItemFlag. */
enum ItemFlag { ItemIsSelectable = 1, ItemIsEditable = 2, ItemIsUserCheckable = 16, ItemIsEnabled = 32 };
/** @brief Qt stub: operator|. */
inline ItemFlag operator|(ItemFlag a, ItemFlag b) { return ItemFlag(int(a) | int(b)); }
/** @brief Qt stub: CheckState. */
enum CheckState { Unchecked = 0, PartiallyChecked = 1, Checked = 2 };
/** @brief Qt stub: SortOrder. */
enum SortOrder { AscendingOrder, DescendingOrder };
/** @brief Qt stub: DateFormat. */
enum DateFormat { TextDate, ISODate, ISODateWithMs = 9 };
/** @brief Qt stub: CaseSensitivity. */
enum CaseSensitivity { CaseInsensitive, CaseSensitive };
/** @brief Qt stub: CursorShape. */
enum CursorShape { ArrowCursor, WaitCursor = 3 };
}

/** @brief Qt stub: QChar. */
class QChar
{
public:
    QChar(); QChar(char c); QChar(int c);
    bool operator==(QChar o) const; bool operator!=(QChar o) const;
};
/** @brief Qt stub: QLatin1Char. */
class QLatin1Char { public: explicit QLatin1Char(char c); operator QChar() const; };
/** @brief Qt stub: QLatin1String. */
class QLatin1String { public: explicit QLatin1String(const char* s); };

/** @brief Qt stub: QString. */
class QString
{
public:
    QString(); QString(const char* s); QString(QChar c); QString(const QString&) = default;
    QString& operator=(const QString&) = default;
    static QString fromStdString(const std::string& s);
    static QString fromUtf8(const QByteArray& b);
    static QString fromLatin1(const char* s);
    static QString number(double v, char format = 'g', int precision = 6);
    static QString number(int v);
    std::string toStdString() const;
    QByteArray toUtf8() const;
    bool isEmpty() const; int size() const; void clear();
    QString arg(const QString& a) const; QString arg(int a) const; QString arg(long long a) const;
    QString arg(unsigned long long a) const; QString arg(double a) const;
    QString mid(int pos, int n = -1) const; QString trimmed() const;
    bool startsWith(const QString& s) const; bool startsWith(QChar c) const;
    bool endsWith(const QString& s, Qt::CaseSensitivity cs = Qt::CaseSensitive) const;
    int indexOf(QChar c, int from = 0) const;
    QString& replace(QChar before, const QString& after);
    double toDouble(bool* ok = nullptr) const; int toInt(bool* ok = nullptr) const;
    QChar& operator[](int i); QChar operator[](int i) const;
    QString& operator+=(const QString& s); QString& operator+=(QChar c);
    bool operator==(const QString& o) const; bool operator!=(const QString& o) const;
    bool operator==(QLatin1String o) const; bool operator!=(QLatin1String o) const;
    bool operator<(const QString& o) const;
};
QString operator+(const QString& a, const QString& b);
QString operator+(const QString& a, QChar b);
QString operator+(QChar a, const QString& b);
QString operator+(const QString& a, const char* b);

/** @brief Qt stub: QList. */
template<class T> class QList
{
public:
    QList(); QList(std::initializer_list<T> l);
    void append(const T& v); void append(const QList<T>& v);
    QList& operator+=(const QList<T>& v); QList& operator+=(const T& v); QList& operator<<(const T& v);
    int size() const; bool isEmpty() const; T value(int i) const; const T& first() const;
    T& operator[](int i); const T& operator[](int i) const; void resize(int n);
    const T* begin() const; const T* end() const; T* begin(); T* end();
};
template<class T> using QVector = QList<T>;

/** @brief Qt stub: QStringList. */
class QStringList : public QList<QString>
{
public:
    QStringList(); QStringList(std::initializer_list<QString> l); QStringList(const QList<QString>& l);
    QString join(const QString& sep) const; QString join(QChar sep) const; void sort();
    QStringList& operator<<(const QString& s); QStringList& operator+=(const QStringList& s);
};

/** @brief Qt stub: QMap. */
template<class K, class V> class QMap
{
public:
    QMap(); QMap(std::initializer_list<std::pair<K, V> > l);
    V value(const K& k, const V& d = V()) const; void insert(const K& k, const V& v); bool contains(const K& k) const;
    V& operator[](const K& k);
    /** @brief Qt stub: const_iterator. */
    struct const_iterator { const K& key() const; const V& value() const; const_iterator& operator++();
                            bool operator!=(const const_iterator&) const; };
    const_iterator constBegin() const; const_iterator constEnd() const;
};
/** @brief Qt stub: QSet. */
template<class T> class QSet { public: void insert(const T& v); QList<T> values() const; };

/** @brief Qt stub: QMetaType. */
class QMetaType { public: enum Type { Double = 6, QString = 10, QVariantMap = 8, QVariantList = 9 }; };

/** @brief Qt stub: QVariant. */
class QVariant
{
public:
    QVariant(); QVariant(int v); QVariant(bool v); QVariant(double v); QVariant(const QString& v);
    QVariant(const char* v); QVariant(const QList<QVariant>& v); QVariant(const QMap<QString, QVariant>& v);
    QVariant(const QStringList& v);
    int userType() const; bool isValid() const;
    QString toString() const; double toDouble(bool* ok = nullptr) const; int toInt(bool* ok = nullptr) const;
    bool toBool() const; QList<QVariant> toList() const; QMap<QString, QVariant> toMap() const;
    QStringList toStringList() const;
};
typedef QList<QVariant> QVariantList;
typedef QMap<QString, QVariant> QVariantMap;

/** @brief Qt stub: QByteArray. */
class QByteArray
{
public:
    QByteArray(); QByteArray(const char* s);
    static QByteArray fromStdString(const std::string& s); std::string toStdString() const;
};

QString qEnvironmentVariable(const char* name);

/** @brief Qt stub: QDateTime. */
class QDateTime
{
public:
    static QDateTime currentDateTime(); static QDateTime fromMSecsSinceEpoch(qint64 ms);
    QDateTime addDays(qint64 d) const; QDateTime toUTC() const; QString toString(Qt::DateFormat f) const;
};

/** @brief Qt stub: QMetaObjectConnection. */
struct QMetaObjectConnection {};
/** @brief Qt stub: QObject. */
class QObject
{
public:
    explicit QObject(QObject* parent = nullptr); virtual ~QObject();
    /**
     * @brief Signal and slot must be callables of the right kinds (checked
     *        here).
     */
    template<class S, class Sig, class R, class Slot>
    static QMetaObjectConnection connect(const S* sender, Sig signal, const R* receiver, Slot slot)
    {
        static_assert(std::is_member_function_pointer<Sig>::value, "signal must be a member function pointer");
        (void)sender; (void)signal; (void)receiver; (void)slot;
        return QMetaObjectConnection();
    }
    QVariant property(const char* name) const; bool setProperty(const char* name, const QVariant& v);
    void deleteLater(); bool blockSignals(bool b);
};
template<class T> T qobject_cast(QObject* o);

class QJsonValue;
/** @brief Qt stub: QJsonParseError. */
class QJsonParseError { public: QString errorString() const; };
/** @brief Qt stub: QJsonObject. */
class QJsonObject
{
public:
    QJsonObject(); QJsonObject(std::initializer_list<std::pair<QString, QJsonValue> > l);
    QVariantMap toVariantMap() const; static QJsonObject fromVariantMap(const QVariantMap& m);
    void insert(const QString& k, const QJsonValue& v);
};
/** @brief Qt stub: QJsonArray. */
class QJsonArray
{
public:
    QJsonArray(); QJsonArray(std::initializer_list<QJsonValue> l); void append(const QJsonValue& v);
};
/** @brief Qt stub: QJsonValue. */
class QJsonValue
{
public:
    QJsonValue(); QJsonValue(const QString& s); QJsonValue(const QJsonObject& o); QJsonValue(const QJsonArray& a);
    QJsonValue(double d); static QJsonValue fromVariant(const QVariant& v);
};
/** @brief Qt stub: QJsonDocument. */
class QJsonDocument
{
public:
    /** @brief Qt stub: JsonFormat. */
    enum JsonFormat { Indented, Compact };
    QJsonDocument(); explicit QJsonDocument(const QJsonObject& o); explicit QJsonDocument(const QJsonArray& a);
    static QJsonDocument fromJson(const QByteArray& b, QJsonParseError* e = nullptr);
    bool isObject() const; QJsonObject object() const; QByteArray toJson(JsonFormat f = Indented) const;
};

/** @brief Qt stub: QIODevice. */
class QIODevice { public: enum OpenModeFlag { ReadOnly = 1, WriteOnly = 2, Text = 16 }; };
/** @brief Qt stub: operator|. */
inline QIODevice::OpenModeFlag operator|(QIODevice::OpenModeFlag a, QIODevice::OpenModeFlag b)
{ return QIODevice::OpenModeFlag(int(a) | int(b)); }
/** @brief Qt stub: QFile. */
class QFile : public QIODevice { public: explicit QFile(const QString& path); bool open(OpenModeFlag m); };
/** @brief Qt stub: QTextStream. */
class QTextStream
{
public:
    explicit QTextStream(QIODevice* d);
    QTextStream& operator<<(const QString& s); QTextStream& operator<<(const char* s);
    QTextStream& operator<<(const QByteArray& s); QTextStream& operator<<(char c);
};

/** @brief Qt stub: QRegularExpressionMatch. */
class QRegularExpressionMatch { public: bool hasMatch() const; };
/** @brief Qt stub: QRegularExpression. */
class QRegularExpression
{
public:
    explicit QRegularExpression(const QString& pattern);
    static QString escape(const QString& s); static QString anchoredPattern(const QString& s);
    QRegularExpressionMatch match(const QString& s) const;
};

/** @brief Qt stub: QColor. */
class QColor { public: QColor(int r, int g, int b); };
/** @brief Qt stub: QBrush. */
class QBrush { public: QBrush(const QColor& c); QBrush(Qt::GlobalColor c); };
/** @brief Qt stub: QIcon. */
class QIcon {};
/** @brief Qt stub: QKeySequence. */
class QKeySequence { public: explicit QKeySequence(const QString& s); };
/** @brief Qt stub: QThread. */
class QThread { public: static void msleep(unsigned long ms); };

/** @brief Qt stub: QCoreApplication. */
class QCoreApplication : public QObject
{
public:
    QCoreApplication(int& argc, char** argv);
    static void setApplicationName(const QString& s); static void setApplicationVersion(const QString& s);
    static QString applicationDirPath(); static void processEvents(); static int exec();
};
/** @brief Qt stub: QApplication. */
class QApplication : public QCoreApplication
{
public:
    QApplication(int& argc, char** argv);
    static void setOverrideCursor(Qt::CursorShape c); static void restoreOverrideCursor();
};
/** @brief Qt stub: QCommandLineOption. */
class QCommandLineOption
{
public:
    QCommandLineOption(const QStringList& names, const QString& description, const QString& valueName = QString(),
                       const QString& defaultValue = QString());
};
/** @brief Qt stub: QCommandLineParser. */
class QCommandLineParser
{
public:
    void setApplicationDescription(const QString& s); void addHelpOption(); void addVersionOption();
    bool addOption(const QCommandLineOption& o); void process(const QCoreApplication& app);
    QString value(const QCommandLineOption& o) const;
};

// ---- widgets ----
/** @brief Qt stub: QLayout. */
class QLayout { public: void setContentsMargins(int, int, int, int); };
/** @brief Qt stub: QWidget. */
class QWidget : public QObject
{
public:
    explicit QWidget(QWidget* parent = nullptr);
    void setWindowTitle(const QString& s); void resize(int w, int h); void show(); void setEnabled(bool b);
    void setToolTip(const QString& s);
};
/** @brief Qt stub: QBoxLayout. */
class QBoxLayout : public QLayout
{
public:
    void addWidget(QWidget* w, int stretch = 0); void addLayout(QLayout* l, int stretch = 0);
};
/** @brief Qt stub: QVBoxLayout. */
class QVBoxLayout : public QBoxLayout { public: QVBoxLayout(); explicit QVBoxLayout(QWidget* parent); };
/** @brief Qt stub: QHBoxLayout. */
class QHBoxLayout : public QBoxLayout { public: QHBoxLayout(); explicit QHBoxLayout(QWidget* parent); };
/** @brief Qt stub: QFormLayout. */
class QFormLayout : public QLayout
{
public:
    QFormLayout(); explicit QFormLayout(QWidget* parent);
    void addRow(const QString& label, QWidget* field); void addRow(QWidget* w);
};
/** @brief Qt stub: QLabel. */
class QLabel : public QWidget { public: explicit QLabel(QWidget* parent = nullptr); void setText(const QString& s); };
/** @brief Qt stub: QAbstractButton. */
class QAbstractButton : public QWidget
{
public:
    using QWidget::QWidget; bool isChecked() const; void setShortcut(const QKeySequence& k);
    void clicked(bool checked = false); void toggled(bool checked);
};
/** @brief Qt stub: QPushButton. */
class QPushButton : public QAbstractButton { public: QPushButton(const QString& text, QWidget* parent = nullptr); };
/** @brief Qt stub: QCheckBox. */
class QCheckBox : public QAbstractButton { public: QCheckBox(const QString& text, QWidget* parent = nullptr); };
/** @brief Qt stub: QLineEdit. */
class QLineEdit : public QWidget
{
public:
    /** @brief Qt stub: EchoMode. */
    enum EchoMode { Normal, Password };
    explicit QLineEdit(QWidget* parent = nullptr); QLineEdit(const QString& text, QWidget* parent = nullptr);
    QString text() const; void setPlaceholderText(const QString& s); void returnPressed();
};
/** @brief Qt stub: QComboBox. */
class QComboBox : public QWidget
{
public:
    explicit QComboBox(QWidget* parent = nullptr);
    void addItem(const QString& s); void clear(); QString currentText() const; void currentTextChanged(const QString& s);
};
/** @brief Qt stub: QDateTimeEdit. */
class QDateTimeEdit : public QWidget
{
public:
    QDateTimeEdit(const QDateTime& dt, QWidget* parent = nullptr);
    void setDisplayFormat(const QString& f); void setCalendarPopup(bool b); QDateTime dateTime() const;
};
/** @brief Qt stub: QSpinBox. */
class QSpinBox : public QWidget
{
public:
    explicit QSpinBox(QWidget* parent = nullptr);
    void setRange(int lo, int hi); void setValue(int v); int value() const; void setSuffix(const QString& s);
};
/** @brief Qt stub: QTextBrowser. */
class QTextBrowser : public QWidget { public: explicit QTextBrowser(QWidget* parent = nullptr); void setHtml(const QString& s); };
/** @brief Qt stub: QSplitter. */
class QSplitter : public QWidget
{
public:
    QSplitter(Qt::Orientation o, QWidget* parent = nullptr); void addWidget(QWidget* w); void setStretchFactor(int i, int f);
};
/** @brief Qt stub: QTabWidget. */
class QTabWidget : public QWidget
{
public:
    explicit QTabWidget(QWidget* parent = nullptr);
    void setTabsClosable(bool b); int addTab(QWidget* w, const QString& label); QWidget* currentWidget() const;
    void setCurrentIndex(int i); void setCurrentWidget(QWidget* w); int count() const; QWidget* widget(int i) const;
    void removeTab(int i); void tabCloseRequested(int index);
};
/** @brief Qt stub: QHeaderView. */
class QHeaderView { public: void setStretchLastSection(bool b); void setDefaultSectionSize(int s); };
/** @brief Qt stub: QAbstractItemView. */
class QAbstractItemView : public QWidget
{
public:
    using QWidget::QWidget;
    /** @brief Qt stub: SelectionBehavior. */
    enum SelectionBehavior { SelectItems, SelectRows };
    /** @brief Qt stub: SelectionMode. */
    enum SelectionMode { NoSelection, SingleSelection, ExtendedSelection = 3 };
    /** @brief Qt stub: EditTrigger. */
    enum EditTrigger { NoEditTriggers = 0 };
    void setSelectionBehavior(SelectionBehavior b); void setSelectionMode(SelectionMode m);
    void setEditTriggers(EditTrigger t);
};
/** @brief Qt stub: QTableWidgetItem. */
class QTableWidgetItem
{
public:
    QTableWidgetItem(); explicit QTableWidgetItem(const QString& text);
    void setToolTip(const QString& s); void setData(int role, const QVariant& v); QVariant data(int role) const;
    QString text() const; int column() const; void setFlags(Qt::ItemFlag f); void setCheckState(Qt::CheckState s);
    Qt::CheckState checkState() const; void setForeground(const QBrush& b); void setBackground(const QBrush& b);
};
/** @brief Qt stub: QTableWidget. */
class QTableWidget : public QAbstractItemView
{
public:
    QTableWidget(int rows, int columns, QWidget* parent = nullptr);
    void setHorizontalHeaderLabels(const QStringList& l); void setSortingEnabled(bool b);
    QHeaderView* horizontalHeader() const; QHeaderView* verticalHeader() const;
    void setRowCount(int n); int rowCount() const; void insertRow(int r);
    void setItem(int r, int c, QTableWidgetItem* it); QTableWidgetItem* item(int r, int c) const;
    QList<QTableWidgetItem*> selectedItems() const; void resizeColumnsToContents(); void sortItems(int c, Qt::SortOrder o);
    bool isRowHidden(int r) const; void setRowHidden(int r, bool hide);
    void itemSelectionChanged(); void cellDoubleClicked(int r, int c);
};
/** @brief Qt stub: QDialog. */
class QDialog : public QWidget
{
public:
    /** @brief Qt stub: DialogCode. */
    enum DialogCode { Rejected, Accepted };
    explicit QDialog(QWidget* parent = nullptr); int exec(); void accept(); void reject();
};
/** @brief Qt stub: QDialogButtonBox. */
class QDialogButtonBox : public QWidget
{
public:
    /** @brief Qt stub: StandardButton. */
    enum StandardButton { Ok = 0x400, Cancel = 0x400000 };
    QDialogButtonBox(int buttons, QWidget* parent = nullptr); void accepted(); void rejected();
};
/** @brief Qt stub: QMessageBox. */
class QMessageBox
{
public:
    /** @brief Qt stub: StandardButton. */
    enum StandardButton { NoButton = 0, Yes = 0x4000, No = 0x10000 };
    static StandardButton warning(QWidget* p, const QString& t, const QString& m);
    static StandardButton information(QWidget* p, const QString& t, const QString& m);
    static StandardButton question(QWidget* p, const QString& t, const QString& m);
};
/** @brief Qt stub: QInputDialog. */
class QInputDialog
{
public:
    static QString getText(QWidget* p, const QString& title, const QString& label, QLineEdit::EchoMode mode,
                           const QString& text, bool* ok);
};
/** @brief Qt stub: QFileDialog. */
class QFileDialog
{
public:
    static QString getSaveFileName(QWidget* p, const QString& caption, const QString& dir, const QString& filter);
};
