/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file qtstub_all.h
 * @brief Qt stand-in for compile checks only (Tests/check_runmanager.sh):
 *        declares the subset of Qt 5.15 / Qt 6 that the RunManager console,
 *        LlrfPanel, LlrfControl and the parts of ParasPVManager they rely on
 *        use, with Qt's signatures, so the compiler checks that code on hosts
 *        without Qt.
 *
 * Nothing is implemented or linked; build the application for real with qmake
 * against Qt.
 */
#pragma once
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>

#define Q_OBJECT
#define Q_PROPERTY(...)
#define Q_ENUMS(...)
#define Q_DECL_EXPORT
#define Q_DECL_IMPORT
#define signals public
#define slots
#define emit
#define QStringLiteral(s) QString(s)

class QObject; class QWidget; class QString; class QVariant; class QByteArray; class QLayout;
class QTreeWidget; class QTreeWidgetItem; class QHeaderView;

namespace Qt {
enum Orientation { Horizontal = 1, Vertical = 2 };
enum ItemDataRole { DisplayRole = 0, UserRole = 0x0100 };
enum AlignmentFlag { AlignLeft = 1, AlignRight = 2, AlignHCenter = 4, AlignTop = 0x20, AlignVCenter = 0x80, AlignCenter = 0x84 };
inline AlignmentFlag operator|(AlignmentFlag a, AlignmentFlag b) { return AlignmentFlag(int(a) | int(b)); }
enum ItemFlag { NoItemFlags = 0, ItemIsSelectable = 1, ItemIsEnabled = 32 };
enum PenStyle { SolidLine = 1, DashLine = 2, DotLine = 3 };
enum FocusPolicy { NoFocus = 0, StrongFocus = 11 };
enum CaseSensitivity { CaseInsensitive = 0, CaseSensitive = 1 };
enum Corner { TopLeftCorner = 0, TopRightCorner = 1 };
enum Key { Key_Escape = 0x01000000, Key_Return = 0x01000004 };
enum WidgetAttribute { WA_DeleteOnClose = 55 };
enum ConnectionType { AutoConnection, DirectConnection, QueuedConnection };
enum SplitBehaviorFlags { KeepEmptyParts = 0, SkipEmptyParts = 1 };
}

template<class T> T qMax(const T& a, const T& b) { return a < b ? b : a; }
template<class T> T qBound(const T& lo, const T& v, const T& hi) { return v < lo ? lo : hi < v ? hi : v; }

class QChar { public: QChar(); QChar(char c); bool operator==(QChar o) const; };

typedef unsigned int quint32;
class QByteArray { public: QByteArray(); QByteArray(const char* s); QByteArray(int size, char c); const char* constData() const;
    int size() const; bool isEmpty() const; QByteArray mid(int pos, int len = -1) const; bool startsWith(const QByteArray& b) const;
    void truncate(int n); QByteArray& append(const char* s, int len); QByteArray& operator+=(const QByteArray& b);
    char& operator[](int i); char operator[](int i) const; };
QByteArray operator+(const QByteArray& a, const QByteArray& b);
bool operator!=(const QByteArray& a, const QByteArray& b);
QByteArray qCompress(const QByteArray& data, int level = -1); QByteArray qUncompress(const QByteArray& data);
bool qEnvironmentVariableIsSet(const char* name);
bool qputenv(const char* name, const QByteArray& value);

class QString
{
public:
    QString(); QString(const char* s); QString(QChar c); QString(const QString&) = default;
    QString& operator=(const QString&) = default;
    static QString fromStdString(const std::string& s);
    static QString fromUtf8(const char* s, int size = -1);
    static QString fromUtf8(const QByteArray& b);
    static QString number(double v, char format = 'g', int precision = 6);
    static QString number(int v, int base = 10);
    std::string toStdString() const;
    bool isEmpty() const; int size() const; void clear(); void chop(int n);
    QString arg(const QString& a) const; QString arg(int a) const; QString arg(double a) const;
    QString arg(const QString& a1, const QString& a2) const; QString arg(const QString& a1, const QString& a2, const QString& a3) const;
    QString mid(int pos, int n = -1) const; QString left(int n) const; QString trimmed() const;
    QString toLower() const; QString toUpper() const; QString toHtmlEscaped() const; QByteArray toLatin1() const;
    class QStringList split(QChar sep, Qt::SplitBehaviorFlags behavior = Qt::KeepEmptyParts) const;
    bool startsWith(const QString& s) const; bool startsWith(QChar c) const; bool endsWith(const QString& s) const; bool endsWith(QChar c) const;
    int indexOf(QChar c, int from = 0) const; int indexOf(const QString& s, int from = 0) const;
    bool contains(const QString& s) const; QByteArray toLocal8Bit() const; int toInt(bool* ok = nullptr) const;
    QString& replace(const QString& before, const QString& after);
    int compare(const QString& other, Qt::CaseSensitivity cs = Qt::CaseSensitive) const;
    double toDouble(bool* ok = nullptr) const;
    QString& operator+=(const QString& s);
    bool operator==(const QString& o) const; bool operator!=(const QString& o) const;
    bool operator<(const QString& o) const;
};
QString operator+(const QString& a, const QString& b);
QString operator+(const QString& a, const char* b);
QString operator+(const char* a, const QString& b);
QString operator+(const QString& a, QChar b);

template<class T> class QList
{
public:
    QList(); QList(std::initializer_list<T> l);
    void append(const T& v); QList& operator<<(const T& v);
    int size() const; bool isEmpty() const; bool contains(const T& v) const;
    const T& at(int i) const; const T& first() const; const T& last() const;
    T value(int i) const; T value(int i, const T& d) const; T& operator[](int i); const T& operator[](int i) const;
    QList& operator+=(const QList& other); int removeAll(const T& v); void removeFirst(); void removeAt(int i); void clear(); int indexOf(const T& v, int from = 0) const;
    const T* begin() const; const T* end() const; T* begin(); T* end();
};
class QStringList : public QList<QString>
{
public:
    QStringList(); QStringList(const QString& s); QStringList(std::initializer_list<QString> l);
    QStringList(const QList<QString>& l);
    QString join(const QString& sep) const;
    QStringList& operator<<(const QString& s);
};

template<class K, class V> class QHash
{
public:
    struct iterator { const K& key() const; V& value() const; iterator& operator++();
                      bool operator!=(const iterator&) const; bool operator==(const iterator&) const; };
    struct const_iterator { const K& key() const; const V& value() const; const_iterator& operator++();
                            bool operator!=(const const_iterator&) const; bool operator==(const const_iterator&) const; };
    iterator insert(const K& k, const V& v); bool contains(const K& k) const;
    V value(const K& k) const; V value(const K& k, const V& d) const; V& operator[](const K& k);
    iterator find(const K& k); const_iterator find(const K& k) const;
    iterator begin(); iterator end(); const_iterator begin() const; const_iterator end() const;
    void clear();
};
template<class K, class V> class QMap
{
public:
    struct iterator { const K& key() const; V& value() const; iterator& operator++(); bool operator!=(const iterator&) const; };
    struct const_iterator { const K& key() const; const V& value() const; const_iterator& operator++();
                            bool operator!=(const const_iterator&) const; bool operator==(const const_iterator&) const;
                            const V& operator*() const; const V* operator->() const; };
    V value(const K& k, const V& d = V()) const; bool contains(const K& k) const; V& operator[](const K& k);
    iterator find(const K& k); iterator end(); iterator begin(); const_iterator constFind(const K& k) const;
    const_iterator constBegin() const; const_iterator constEnd() const; const_iterator begin() const; const_iterator end() const;
    iterator insert(const K& k, const V& v); void clear(); int remove(const K& k); QList<K> keys() const;
    int size() const; bool isEmpty() const;
};
template<class T> class QSet { public: void insert(const T& v); bool contains(const T& v) const; bool remove(const T& v); int size() const; };

class QMetaType { public: enum Type { Double = 6, QString = 10, QVariantList = 9, QStringList = 11, QVariantMap = 8 }; };

class QVariant
{
public:
    QVariant(); QVariant(int v); QVariant(bool v); QVariant(double v); QVariant(const QString& v);
    QVariant(const char* v); QVariant(const QList<QVariant>& v); QVariant(const QStringList& v);
    QVariant(const QMap<QString, QVariant>& v);
    enum Type { Invalid = 0, Double = 6, Map = 8, List = 9, String = 10, StringList = 11 };
    Type type() const; QMap<QString, QVariant> toMap() const;
    int userType() const; bool isValid() const;
    QString toString() const; double toDouble(bool* ok = nullptr) const; int toInt(bool* ok = nullptr) const;
    QList<QVariant> toList() const; QStringList toStringList() const;
};
typedef QList<QVariant> QVariantList;

class QColor { public: QColor(); QColor(const char* name); QColor(const QString& name); };
class QBrush { public: QBrush(); QBrush(const QColor& c); };
class QSize { public: QSize(int w, int h); };

struct QMetaObjectConnection {};
class QObject
{
public:
    explicit QObject(QObject* parent = nullptr); virtual ~QObject();
    template<class S, class Sig, class R, class Slot>
    static QMetaObjectConnection connect(const S* sender, Sig signal, const R* receiver, Slot slot,
                                         Qt::ConnectionType type = Qt::AutoConnection) { (void)sender; (void)signal; (void)receiver; (void)slot; (void)type; return {}; }
    template<class S, class Sig, class Fn>
    static QMetaObjectConnection connect(const S* sender, Sig signal, Fn fn) { (void)sender; (void)signal; (void)fn; return {}; }
    void setProperty(const char* name, const QVariant& v); QVariant property(const char* name) const;
    virtual bool eventFilter(class QObject* watched, class QEvent* event); void installEventFilter(QObject* filter);
    bool blockSignals(bool block); void setObjectName(const QString& name); QString objectName() const;
    template<class T> T findChild(const QString& name = QString()) const;
    template<class T> QList<T> findChildren(const QString& name = QString()) const;
};
class QEvent { public: enum Type { None = 0, FocusOut = 9, KeyPress = 6, Leave = 11, MouseMove = 5 }; Type type() const; virtual ~QEvent(); };
class QPoint { public: QPoint(); QPoint(int x, int y); int x() const; int y() const; };
class QKeyEvent : public QEvent { public: int key() const; };
class QMouseEvent : public QEvent { public: QPoint pos() const; };
class QMetaObject
{
public:
    template<class Fn> static bool invokeMethod(QObject* context, Fn fn, Qt::ConnectionType type = Qt::AutoConnection) { (void)context; (void)fn; (void)type; return true; }
};
template<class T> class QPointer
{
public:
    QPointer(); QPointer(T* p); QPointer& operator=(T* p); T* data() const; operator bool() const; T* operator->() const;
};

class QCoreApplication : public QObject
{
public:
    QCoreApplication(int& argc, char** argv);
    static QString applicationDirPath(); static void setApplicationName(const QString& n);
    static QCoreApplication* instance();
    static void setApplicationVersion(const QString& v); static int exec(); static QStringList arguments();
};
class QApplication : public QCoreApplication { public: QApplication(int& argc, char** argv); };
class QCommandLineOption
{
public:
    QCommandLineOption(const QStringList& names, const QString& description, const QString& valueName = QString());
};
class QCommandLineParser
{
public:
    void setApplicationDescription(const QString& d); QCommandLineOption addHelpOption();
    QCommandLineOption addVersionOption(); bool addOption(const QCommandLineOption& o);
    void process(const QCoreApplication& app); QString value(const QCommandLineOption& o) const;
};
class QDir { public: QDir(const QString& path = QString()); static QDir current(); QString filePath(const QString& f) const;
             static bool isAbsolutePath(const QString& p); };
class QFileInfo { public: QFileInfo(const QString& f); bool isReadable() const; bool exists() const; bool isDir() const; QString fileName() const;
                  QDir absoluteDir() const; };
class QIODevice : public QObject { public: enum OpenModeFlag { ReadOnly = 1, WriteOnly = 2, Text = 0x10 }; };
inline QIODevice::OpenModeFlag operator|(QIODevice::OpenModeFlag a, QIODevice::OpenModeFlag b) { return QIODevice::OpenModeFlag(int(a) | int(b)); }
class QFile : public QIODevice { public: explicit QFile(const QString& name); bool open(OpenModeFlag mode); void close();
    QByteArray readAll(); long long write(const QByteArray& data); long long write(const char* data, long long len); };
class QCryptographicHash { public: enum Algorithm { Sha256 = 4 }; static QByteArray hash(const QByteArray& data, Algorithm a); };
class QRandomGenerator { public: static QRandomGenerator* global(); quint32 generate(); };
class QDataStream { public: enum Version { Qt_5_0 = 13 }; enum Status { Ok = 0 };
    explicit QDataStream(const QByteArray& data); QDataStream(QByteArray* data, QIODevice::OpenModeFlag mode);
    void setVersion(int v); Status status() const;
    QDataStream& operator<<(const QString& s); QDataStream& operator>>(QString& s);
    template<class K, class V> QDataStream& operator<<(const QMap<K, V>& m); template<class K, class V> QDataStream& operator>>(QMap<K, V>& m); };
class QTextStream { public: explicit QTextStream(QIODevice* device); bool atEnd() const; QString readLine(); };
template<class A, class B> struct QPair { A first; B second; };
template<class A, class B> QPair<A, B> qMakePair(const A& a, const B& b);
#define qPrintable(s) ((s).toLocal8Bit().constData())
class QSettings
{
public:
    enum Format { NativeFormat, IniFormat };
    QSettings(const QString& file, Format format, QObject* parent = nullptr);
    void beginGroup(const QString& prefix); void endGroup();
    QVariant value(const QString& key, const QVariant& defaultValue = QVariant()) const;
};
class QDateTime { public: static QDateTime currentDateTime(); QString toString(const QString& format) const; };
class QHostInfo { public: static QString localHostName(); };
class QTimer : public QObject
{
public:
    explicit QTimer(QObject* parent = nullptr); void start(int msec);
    void timeout();
};

/* ---- widgets ------------------------------------------------------------ */
class QWidget : public QObject
{
public:
    explicit QWidget(QWidget* parent = nullptr);
    void setStyleSheet(const QString& s); void setToolTip(const QString& t); void setEnabled(bool on);
    void setVisible(bool on); void setMinimumWidth(int w); void setMinimumHeight(int h); void setMinimumSize(int w, int h);
    void setWindowTitle(const QString& t); void resize(int w, int h); void show(); void showMaximized();
    void raise(); void activateWindow();
    int width() const; int height() const; class QRect rect() const; void update();
    virtual void paintEvent(class QPaintEvent* event);
    void setAttribute(Qt::WidgetAttribute a, bool on = true);
    void setFixedSize(int w, int h); void setGeometry(int x, int y, int w, int h); void setMouseTracking(bool on);
    bool hasFocus() const; void clearFocus(); void setFocusPolicy(Qt::FocusPolicy p); class QFont font() const;
    void setMaximumHeight(int h); void setFont(const class QFont& f);
    virtual void mouseMoveEvent(QMouseEvent* event); virtual void leaveEvent(QEvent* event);
};
class QLayoutItem { public: virtual ~QLayoutItem(); virtual QWidget* widget(); };
class QLayout : public QObject
{
public:
    void setContentsMargins(int l, int t, int r, int b); void setSpacing(int s);
    virtual QLayoutItem* takeAt(int index);
};
class QBoxLayout : public QLayout
{
public:
    void addWidget(QWidget* w, int stretch = 0); void addLayout(QLayout* l, int stretch = 0);
    void addSpacing(int size); void addStretch(int stretch = 0);
};
class QHBoxLayout : public QBoxLayout { public: QHBoxLayout(); explicit QHBoxLayout(QWidget* parent); };
class QVBoxLayout : public QBoxLayout { public: QVBoxLayout(); explicit QVBoxLayout(QWidget* parent); };
class QGridLayout : public QLayout
{
public:
    QGridLayout(); explicit QGridLayout(QWidget* parent); void addWidget(QWidget* w, int row, int column);
    void setHorizontalSpacing(int s);
};
class QFormLayout : public QLayout
{
public:
    QFormLayout(); explicit QFormLayout(QWidget* parent);
    void addRow(const QString& label, QWidget* field); void addRow(QWidget* widget); void addRow(QLayout* layout);
};
class QFrame : public QWidget { public: enum Shape { NoFrame = 0, Box = 1 }; void setFrameShape(Shape s); };
class QLabel : public QFrame
{
public:
    explicit QLabel(QWidget* parent = nullptr); explicit QLabel(const QString& text, QWidget* parent = nullptr);
    void setText(const QString& t); QString text() const; void setAlignment(Qt::AlignmentFlag a); void setWordWrap(bool on);
    void clear();
};
class QAbstractButton : public QWidget
{
public:
    void setText(const QString& t); void setChecked(bool on); void click(); void setCheckable(bool on); bool isChecked() const;
    void clicked(bool checked = false);
};
class QPushButton : public QAbstractButton
{
public:
    explicit QPushButton(QWidget* parent = nullptr); explicit QPushButton(const QString& text, QWidget* parent = nullptr);
};
class QRadioButton : public QAbstractButton { public: explicit QRadioButton(const QString& text = QString(), QWidget* parent = nullptr); };
class QCheckBox : public QAbstractButton { public: explicit QCheckBox(const QString& text, QWidget* parent = nullptr); };
class QLineEdit : public QWidget
{
public:
    explicit QLineEdit(QWidget* parent = nullptr); QString text() const; void setPlaceholderText(const QString& t);
    void setText(const QString& t); void setAlignment(Qt::AlignmentFlag a); void setModified(bool on); bool isModified() const;
    void returnPressed(); void editingFinished();
};
class QComboBox : public QWidget
{
public:
    explicit QComboBox(QWidget* parent = nullptr); void setEditable(bool on); void addItems(const QStringList& t);
    QString currentText() const; void clear(); void setCurrentIndex(int i); int count() const;
    void activated(int index);
};
class QStackedWidget : public QWidget
{
public:
    explicit QStackedWidget(QWidget* parent = nullptr); int addWidget(QWidget* w); void setCurrentIndex(int i);
    QWidget* currentWidget() const; QWidget* widget(int i) const;
};
class QTabWidget : public QWidget
{
public:
    explicit QTabWidget(QWidget* parent = nullptr); int addTab(QWidget* page, const QString& label);
    int currentIndex() const; void setCurrentIndex(int i); void currentChanged(int index);
    void setCornerWidget(QWidget* w, Qt::Corner corner = Qt::TopRightCorner);
};
class QGroupBox : public QWidget { public: explicit QGroupBox(const QString& title, QWidget* parent = nullptr); };
class QSplitter : public QFrame
{
public:
    explicit QSplitter(Qt::Orientation o, QWidget* parent = nullptr); void addWidget(QWidget* w);
    void setStretchFactor(int index, int stretch); void setSizes(const QList<int>& sizes);
};
class QAbstractScrollArea : public QFrame {};
class QScrollArea : public QAbstractScrollArea
{
public:
    explicit QScrollArea(QWidget* parent = nullptr); void setWidgetResizable(bool on); void setWidget(QWidget* w);
};
class QHeaderView : public QWidget
{
public:
    enum ResizeMode { Interactive, Stretch = 1, Fixed = 2, ResizeToContents = 3 };
    void setSectionResizeMode(int logicalIndex, ResizeMode mode); void setStretchLastSection(bool on);
    void setDefaultSectionSize(int size); void sectionClicked(int logicalIndex);
};
class QAbstractItemView : public QAbstractScrollArea
{
public:
    enum SelectionMode { NoSelection, SingleSelection = 1 };
    enum SelectionBehavior { SelectItems, SelectRows = 1 };
    enum EditTrigger { NoEditTriggers = 0 };
    void setSelectionMode(SelectionMode m); void setSelectionBehavior(SelectionBehavior b);
    void setEditTriggers(EditTrigger t); void scrollToBottom();
};
class QTreeWidgetItem
{
public:
    explicit QTreeWidgetItem(QTreeWidget* view); explicit QTreeWidgetItem(QTreeWidgetItem* parent);
    void setText(int column, const QString& t); QString text(int column) const;
    void setData(int column, int role, const QVariant& v); QVariant data(int column, int role) const;
    void setExpanded(bool on); void setForeground(int column, const QBrush& b); void setBackground(int column, const QBrush& b);
    void setToolTip(int column, const QString& t);
};
class QModelIndex { public: QModelIndex(); bool isValid() const; int row() const; };
class QTreeWidget : public QAbstractItemView
{
public:
    void setFirstColumnSpanned(int row, const QModelIndex& parent, bool span);
    int indexOfTopLevelItem(QTreeWidgetItem* item) const;
    explicit QTreeWidget(QWidget* parent = nullptr); void setColumnCount(int n);
    void setHeaderLabels(const QStringList& l); QHeaderView* header() const; void clear();
    QTreeWidgetItem* currentItem() const; void setCurrentItem(QTreeWidgetItem* i); void scrollToItem(const QTreeWidgetItem* i);
};
class QFont { public: enum Weight { Normal = 50, Bold = 75 }; QFont(); QFont(const QString& family, int pointSize = -1, int weight = -1); void setBold(bool on); };
class QTableWidgetItem { public: explicit QTableWidgetItem(const QString& text); QString text() const; void setToolTip(const QString& t);
    void setText(const QString& t); QFont font() const; void setFont(const QFont& f); void setBackground(const QBrush& b);
    void setForeground(const QBrush& b); void setFlags(Qt::ItemFlag f); void setTextAlignment(int a); };
class QTableWidget : public QAbstractItemView
{
public:
    QTableWidget(int rows, int columns, QWidget* parent = nullptr);
    void setHorizontalHeaderLabels(const QStringList& l); QHeaderView* horizontalHeader() const;
    QHeaderView* verticalHeader() const; void setRowCount(int n); void setItem(int r, int c, QTableWidgetItem* i);
    QTableWidgetItem* item(int r, int c) const; int currentRow() const; void resizeColumnsToContents();
    int rowCount() const; void insertRow(int r); void setSpan(int r, int c, int rows, int cols);
    void setCellWidget(int r, int c, QWidget* w); QTableWidgetItem* horizontalHeaderItem(int c) const;
};
class QListWidget : public QAbstractItemView
{
public:
    explicit QListWidget(QWidget* parent = nullptr); void clear(); void addItems(const QStringList& l);
};
class QStatusBar : public QWidget
{
public:
    void addWidget(QWidget* w, int stretch = 0); void showMessage(const QString& text, int timeout = 0);
};
class QMainWindow : public QWidget
{
public:
    explicit QMainWindow(QWidget* parent = nullptr); void setCentralWidget(QWidget* w); QStatusBar* statusBar() const;
    class QMenuBar* menuBar() const;
};
class QAction : public QObject { public: void triggered(bool checked = false); };
class QMenu : public QWidget { public: QAction* addAction(const QString& text); };
class QMenuBar : public QWidget { public: QMenu* addMenu(const QString& title); };
class QDialog : public QWidget
{
public:
    enum DialogCode { Rejected, Accepted };
    explicit QDialog(QWidget* parent = nullptr); int exec(); void accept(); void reject();
};
class QDialogButtonBox : public QWidget
{
public:
    enum StandardButton { NoButton = 0, Ok = 0x400, Cancel = 0x400000 };
    struct StandardButtons { StandardButtons(StandardButton b); };
    explicit QDialogButtonBox(StandardButtons buttons, QWidget* parent = nullptr);
    void accepted(); void rejected();
};
inline QDialogButtonBox::StandardButtons operator|(QDialogButtonBox::StandardButton a, QDialogButtonBox::StandardButton) { return a; }
class QMessageBox : public QDialog
{
public:
    enum StandardButton { NoButton = 0, Yes = 0x4000, No = 0x10000 };
    struct StandardButtons { StandardButtons(StandardButton b); };
    static StandardButton question(QWidget* parent, const QString& title, const QString& text,
                                   StandardButtons buttons, StandardButton defaultButton = NoButton);
    static StandardButton critical(QWidget* parent, const QString& title, const QString& text,
                                   StandardButtons buttons = StandardButtons(NoButton),
                                   StandardButton defaultButton = NoButton);
};
inline QMessageBox::StandardButtons operator|(QMessageBox::StandardButton a, QMessageBox::StandardButton) { return a; }
/** @brief Painting (LlrfPanel's WaveformView). */
template<class T> class QVector {
public:
    QVector(); void clear(); void reserve(int n); void append(const T& v); int size() const; void resize(int n); bool isEmpty() const;
    const T* begin() const; const T* end() const; T* begin(); T* end(); const T& operator[](int i) const; T& operator[](int i);
};
class QPointF { public: QPointF(); QPointF(double x, double y); };
class QRect { public: QRect(); };
class QRectF { public: QRectF(double x, double y, double w, double h); double left() const; double top() const;
                       double bottom() const; double right() const; double width() const; double height() const; };
class QPolygonF { public: QPolygonF(); QPolygonF& operator<<(const QPointF& p); };
class QPen { public: QPen(const QColor& c, double width = 1, Qt::PenStyle style = Qt::SolidLine); };
class QPaintEvent;
class QPainter {
public:
    enum RenderHint { Antialiasing = 1 };
    explicit QPainter(QWidget* device); void setRenderHint(RenderHint hint, bool on = true);
    void fillRect(const QRect& r, const QColor& c); void setPen(const QPen& p); void setPen(const QColor& c);
    void drawRect(const QRectF& r); void drawText(const QPointF& p, const QString& text); void drawPolyline(const QPolygonF& p);
    void drawText(const QRectF& r, int flags, const QString& text); void drawLine(const QPointF& a, const QPointF& b);
    void setFont(const QFont& f); const QFont& font() const;
};


