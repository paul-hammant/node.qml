#include "engine.h"
#include "engine_p.h"

#include "globalextensions.h"
#include "moduleobject.h"
#include "modules/filesystem.h"
#include "modules/os.h"
#include "modules/path.h"
#include "modules/util.h"
#include "types/buffer.h"
#include "types/errnoexception.h"

#include <QCoreApplication>
#include <QJSEngine>
#include <QTimerEvent>

#include <QJSEngine>

using namespace NodeQml;

class NextTickEvent : public QEvent
{
public:
    NextTickEvent(const QJSValue &callback) :
        QEvent(NextTickEvent::eventType()),
        m_callback(callback)
    {

    }

    QJSValue callback() const
    {
        return m_callback;
    }

    static QEvent::Type eventType()
    {
        if (m_type == QEvent::None)
            m_type = static_cast<QEvent::Type>(QEvent::registerEventType());
        return m_type;
    }

private:
    static QEvent::Type m_type;
    QJSValue m_callback;
};

QEvent::Type NextTickEvent::m_type = QEvent::None;

Engine::Engine(QJSEngine *jsEngine, QObject *parent) :
    QObject(parent),
    d_ptr(new EnginePrivate(jsEngine, this))
{

}

QJSValue Engine::require(const QString &id)
{
    Q_D(Engine);
    return d->require(id);
}

bool Engine::hasException() const
{
    Q_D(const Engine);
    return d->m_jsEngine->hasUncaughtException();
}

QHash<QJSEngine *, EnginePrivate*> EnginePrivate::m_nodeEngines;

EnginePrivate *EnginePrivate::get(QJSEngine *jsEngine)
{
    return m_nodeEngines.value(jsEngine);
}

EnginePrivate::EnginePrivate(QJSEngine *jsEngine, Engine *engine) :
    QObject(engine),
    q_ptr(engine),
    m_jsEngine(jsEngine)
{
    /// TODO: Mutex
    m_nodeEngines.insert(m_jsEngine, this);

    NodeQml::GlobalExtensions::init(m_jsEngine);
    registerTypes();
    /// TODO: Core modules should not be loaded unless required
    registerModules();
}

EnginePrivate::~EnginePrivate()
{
    m_nodeEngines.remove(m_jsEngine);
}

/*!
  \internal
  Checks whether any code (e.g. timeout callbacks) is pending execution. Emits \l {Engine::quit}
  signal when nothing left.
*/
void EnginePrivate::doneCheck()
{
    Q_Q(Engine);
    qApp->processEvents();
    if (m_intervalCallbacks.isEmpty() && m_timeoutCallbacks.isEmpty())
        emit q->quit();
}

void EnginePrivate::exceptionCheck()
{
    Q_Q(Engine);

    if (!m_jsEngine->hasUncaughtException())
        return;

    QJSValue ex = m_jsEngine->uncaughtException();

    /// TODO: Move output to nodeqml binary
    qDebug("Exception: %s", qPrintable(ex.property("message").toString()));
    const auto stack = ex.property("stack").toString().split('\n');
    for (const auto& frame : stack) {
        qDebug("    %s", qPrintable(frame));
    }

    /// TODO: process.on('uncaughtException')

    //emit q->exception(new QJSValuePrivate(ex.asReturnedValue()));
    emit q->quit(1);
}

bool EnginePrivate::hasNativeModule(const QString &id) const
{
    return m_coreModules.contains(id);
}

QJSValue EnginePrivate::nativeModule(const QString &id) const
{
    return m_coreModules.value(id);
}

void EnginePrivate::cacheModule(const QString &id, QJSValue module)
{
    Q_ASSERT(!m_cachedModules.contains(id));
    m_cachedModules[id] = module;
}

bool EnginePrivate::hasCachedModule(const QString &id) const
{
    return m_cachedModules.contains(id);
}

QJSValue EnginePrivate::cachedModule(const QString &id) const
{
    return m_cachedModules.value(id);
}

QJSValue EnginePrivate::require(const QString &id)
{
    QJSValue returnValue(ModuleObject::require(m_jsEngine, id));

    doneCheck();

    return returnValue;
}

QJSValue EnginePrivate::setTimeout(const QJSValueList &args)
{
    if (args.length() < 2)
        return m_jsEngine->throwError("setTimeout: missing arguments");

    QJSValue cb = args[0];

    if (!cb.isCallable())
        return m_jsEngine->throwError(QJSValue::TypeError, "setTimeout: callback must be a function");

    if (!args[1].isNumber())
        return m_jsEngine->throwError(QJSValue::TypeError, "setTimeout: timeout must be an integer");

    int delay = args[1].toInt();
    if (delay <= 0)
        delay = 1;

    const int timerId = startTimer(delay, Qt::PreciseTimer);
    if (!timerId)
        return m_jsEngine->throwError("setTimeout: cannot start timer");

    m_timeoutCallbacks[timerId] = cb;

    /// TODO: Return an object similar to Node's
    return timerId;
}

QJSValue EnginePrivate::clearTimeout(const QJSValueList &args)
{
    if (args.length() < 1)
        return m_jsEngine->throwError("clearTimeout: missing arguments");

    if (!args[0].isNumber())
        return m_jsEngine->throwError(QJSValue::TypeError, "clearTimeout: timeout must be an integer (at the moment)");

    const int timerId = args[0].toInt();
    if (m_timeoutCallbacks.contains(timerId)) {
        killTimer(timerId);
        m_timeoutCallbacks.remove(timerId);
    }

    return QJSValue::UndefinedValue;
}

QJSValue EnginePrivate::setInterval(const QJSValueList &args)
{
    if (args.length() < 2)
        return m_jsEngine->throwError("setInterval: missing arguments");

    QJSValue cb = args[0];

    if (!cb.isCallable())
        return m_jsEngine->throwError(QJSValue::TypeError, "setInterval: callback must be a function");

    if (!args[1].isNumber())
        return m_jsEngine->throwError(QJSValue::TypeError, "setInterval: timeout must be an integer");

    int delay = args[1].toInt();
    if (delay <= 0)
        delay = 1;

    const int timerId = startTimer(delay, Qt::PreciseTimer);
    if (!timerId)
        return m_jsEngine->throwError("setInterval: cannot start timer");

    m_intervalCallbacks[timerId] = cb;

    /// TODO: Return an object similar to Node's
    return timerId;
}

QJSValue EnginePrivate::clearInterval(const QJSValueList &args)
{
    if (args.length() < 1)
        return m_jsEngine->throwError("clearInterval: missing arguments");

    if (!args[0].isNumber())
        return m_jsEngine->throwError(QJSValue::TypeError, "clearInterval: timeout must be an integer (at the moment)");

    const int timerId = args[0].toInt();
    if (!m_intervalCallbacks.contains(timerId)) {
        killTimer(timerId);
        m_intervalCallbacks.remove(timerId);
    }

    return QJSValue::UndefinedValue;
}

QJSValue EnginePrivate::nextTick(const QJSValueList &args)
{
    if (args.isEmpty())
        return m_jsEngine->throwError("setInterval: missing arguments");

    QJSValue cb = args[0];

    if (!cb.isCallable())
        return m_jsEngine->throwError(QJSValue::TypeError, "setInterval: callback must be a function");

    NextTickEvent *e = new NextTickEvent(cb);
    qApp->postEvent(this, e, INT_MAX);

    return QJSValue::UndefinedValue;
}

QJSValue EnginePrivate::throwErrnoException(int errorNo, const QString &syscall)
{
    const QString message = QString::fromLocal8Bit(strerror(errorNo));
    return m_jsEngine->throwError(message);
}

void EnginePrivate::customEvent(QEvent *event)
{
    if (event->type() != NextTickEvent::eventType()) {
        QObject::customEvent(event);
        return;
    }

    event->accept();

    NextTickEvent *e = reinterpret_cast<NextTickEvent *>(event);
    QJSValue cb = e->callback();
    cb.call();
}

void EnginePrivate::timerEvent(QTimerEvent *event)
{
    const int timerId = event->timerId();

    QJSValue cb;

    if (m_timeoutCallbacks.contains(timerId)) {
        killTimer(timerId);
        cb = m_timeoutCallbacks.take(timerId);
    } else if (m_intervalCallbacks.contains(timerId)) {
        cb = m_intervalCallbacks.value(timerId);
    } else {
        return;
    }

    event->accept();

    cb.call();

    doneCheck();
}

void EnginePrivate::registerTypes()
{
    qmlRegisterType<Buffer>("NodeQml", 1, 0, "Buffer");
    qmlRegisterType<ErrnoExceptionObject>("NodeQml", 1, 0, "ErrnoExceptionObject");
}

void EnginePrivate::registerModules()
{
    m_coreModules.insert("fs", m_jsEngine->newQObject(new FileSystemModule(this)));
    m_coreModules.insert("os", m_jsEngine->newQObject(new OsModule(this)));
    m_coreModules.insert("path", m_jsEngine->newQObject(new PathModule(this)));
    m_coreModules.insert("util", m_jsEngine->newQObject(new UtilModule(this)));
}
