// The same as qt.steps, by hand: texts, lists and variants, objects and their children, signals of Qt and one of our own, timers, and a widget that paints into an image.
#include <cstdio>
#include <cstring>
#include <QtCore/QtCore>
#include <QtGui/QtGui>
#include <QtWidgets/QtWidgets>

static void print(long long n) { std::printf("%lld\n", n); }
static void text(const char* s) { std::printf("%s\n", s); }
static void text(const QString& s) { text(s.toUtf8().constData()); }

struct Listener : QObject {
    bool event(QEvent* e) override {
        print(e->type());
        return QObject::event(e);
    }
};

struct Canvas : QWidget {
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(2, 1, 5, 3, QColor(200, 100, 50));
        print(width());
    }
};

// What moc would write for a class with `signals: void said(int);` and `public slots: void hear(int);`, as a language without moc has to.
static void static_metacall(QObject*, QMetaObject::Call, int id, void** values) { // only asked to do `hear`
    print(id);
    print(*static_cast<int*>(values[1]));
}
struct Strings {
    uint places[10];
    char all[24];
};
static const Strings strings = {{40, 7, 48, 4, 53, 0, 54, 1, 56, 4}, "Speaker\0said\0\0n\0hear"}; // where each begins, and its length
static const uint table[] = {10, 0, 0, 0, 2, 14, 0, 0, 0, 0, 0, 0, 0, 1,
                             1, 1, 26, 2, 0x06, 1,  // said: its name, one parameter, where that is described, no tag, a public signal, its first type
                             4, 1, 29, 2, 0x0a, 3,  // hear, a public slot
                             QMetaType::Void, QMetaType::Int, 3, QMetaType::Void, QMetaType::Int, 3, 0};
static const QtPrivate::QMetaTypeInterface* types[5];
static QMetaObject speaker;
struct Speaker : QObject {
    const QMetaObject* metaObject() const override { return &speaker; }
};

int main() {
    char name[] = "client", platform[] = "-platform", offscreen[] = "offscreen";
    char* words[] = {name, platform, offscreen, nullptr};
    int count = 3;
    QApplication app(count, words);
    print(count);
    QCoreApplication::setApplicationName(QString::fromUtf8("linked"));
    text(QCoreApplication::applicationName());
    text(QGuiApplication::platformName());

    QString greeting = QString::fromUtf8("Gr\xc3\xbc\xc3\x9f" "e, \xe4\xb8\x96\xe7\x95\x8c");
    print(greeting.size());
    greeting.append(QString::fromUtf8("!"));
    const QByteArray bytes = greeting.toUtf8();
    print(bytes.size());
    text(bytes.constData());
    print(QString::fromUtf8(bytes.constData()) == greeting);

    QList<int> numbers;
    numbers.append(7);
    numbers.append(35);
    numbers.append(numbers.at(0) + numbers.at(1));
    print(numbers.size());
    print(numbers.at(2));
    QStringList names;
    names.append(QString::fromUtf8("bolt"));
    names.append(QString::fromUtf8("nut"));
    text(names.join(QString::fromUtf8(" and ")));
    const QVariant number(42), word(greeting);
    print(number.typeId());
    text(number.toString());
    text(word.toString());

    // A signal of Qt's, by a pointer to it, and a function of ours.
    QObject* const parent = new QObject;
    parent->setObjectName(QString::fromUtf8("parent"));
    for (const char* child : {"first", "second"}) {
        QObject* const one = new QObject(parent);
        one->setObjectName(QString::fromUtf8(child));
        QObject::connect(one, &QObject::destroyed, one, [](QObject* gone) { text(gone->objectName()); });
    }
    print(parent->children().size());
    delete parent;

    Listener listener;
    QEvent own(QEvent::User);
    print(QCoreApplication::sendEvent(&listener, &own));
    QCoreApplication::postEvent(&listener, new QEvent(QEvent::Type(QEvent::User + 1)));

    // By the names of a signal and a slot: it ends the event loop.
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, "2timeout()", &app, "1quit()");
    timer.start(20);
    QCoreApplication::sendPostedEvents();
    print(QCoreApplication::exec());

    QPushButton button;
    button.setCheckable(true);
    QObject::connect(&button, &QAbstractButton::clicked, &button, [](bool now) { print(now); });
    button.click();
    button.click();

    Canvas canvas;
    canvas.resize(12, 8);
    QImage image(12, 8, QImage::Format_RGB32);
    image.fill(0xffffffffu);
    canvas.render(&image, QPoint(), QRegion(), QWidget::RenderFlags());
    long long sum = 0;
    for (int i = 0; i < 12 * 8; ++i) sum += reinterpret_cast<const int*>(image.constBits())[i];
    print(sum);
    print(image.pixel(2, 1));

    speaker.d.superdata = &QObject::staticMetaObject;
    speaker.d.stringdata = strings.places;
    speaker.d.data = table;
    speaker.d.static_metacall = static_metacall;
    types[2] = types[4] = QMetaType(QMetaType::Int).iface();
    speaker.d.metaTypes = types;
    Speaker one, other;
    text(one.metaObject()->className());
    print(one.inherits("QObject"));
    print(speaker.indexOfSignal("said(int)") - speaker.methodOffset());
    QObject::connect(&one, "2said(int)", &other, "1hear(int)");
    int said = 1234;
    void* values[] = {nullptr, &said};
    QMetaObject::activate(&one, &speaker, 0, values);
}
