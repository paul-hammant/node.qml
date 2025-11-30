#include "buffer.h"

#include "../engine_p.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QtEndian>
#include <QJSEngine>

using namespace NodeQml;

Buffer::Buffer(QObject *parent) :
    QObject(parent)
{
}

Buffer::Buffer(const QByteArray &data, QObject *parent) :
    QObject(parent),
    m_data(data)
{
}

int Buffer::length() const
{
    return m_data.length();
}

BufferEncoding Buffer::parseEncoding(const QString &str)
{
    const static QHash<QString, BufferEncoding> encodings = {
        {"hex", BufferEncoding::Hex},
        {"utf8", BufferEncoding::Utf8},
        {"utf-8", BufferEncoding::Utf8},
        {"ascii", BufferEncoding::Ascii},
        {"binary", BufferEncoding::Binary},
        {"base64", BufferEncoding::Base64},
        {"raw", BufferEncoding::Raw},
        {"ucs2", BufferEncoding::Ucs2},
        {"ucs-2", BufferEncoding::Ucs2},
        {"utf16le", BufferEncoding::Utf16le},
        {"utf-16le", BufferEncoding::Utf16le}
    };

    const QString encodingStr = str.toLower();

    if (!encodings.contains(encodingStr))
        return BufferEncoding::Invalid;
    return encodings.value(encodingStr);
}

bool Buffer::isEncoding(const QString &str)
{
    return parseEncoding(str) != BufferEncoding::Invalid;
}

int Buffer::byteLength(const QString &str, BufferEncoding encoding)
{
    return fromString(str, encoding).length();
}

QByteArray Buffer::fromString(const QString &str, BufferEncoding encoding)
{
    switch (encoding) {
    case BufferEncoding::Ascii:
    case BufferEncoding::Binary:
    case BufferEncoding::Raw:
        return str.toLatin1();
    case BufferEncoding::Base64:
        return QByteArray::fromBase64(str.toLatin1());
    case BufferEncoding::Hex:
        return QByteArray::fromHex(str.toLatin1());
    case BufferEncoding::Ucs2:
    case BufferEncoding::Utf16le:
        return QByteArray(reinterpret_cast<const char*>(str.constData()), str.length() * 2);
    case BufferEncoding::Utf8:
    case BufferEncoding::Invalid:
    default:
        return str.toUtf8();
    }
}

QString Buffer::toString(const QString &encodingStr, int start, int end)
{
    BufferEncoding encoding = parseEncoding(encodingStr);
    if (encoding == BufferEncoding::Invalid) {
        // TODO: Throw error
        return QString();
    }

    if (end == -1)
        end = m_data.length();

    QByteArray data = m_data.mid(start, end - start);

    switch (encoding) {
    case BufferEncoding::Ascii:
    case BufferEncoding::Binary:
    case BufferEncoding::Raw:
        return QString::fromLatin1(data);
    case BufferEncoding::Base64:
        return data.toBase64();
    case BufferEncoding::Hex:
        return data.toHex();
    case BufferEncoding::Ucs2:
    case BufferEncoding::Utf16le:
        return QString::fromUtf16(reinterpret_cast<const ushort*>(data.constData()), data.length() / 2);
    case BufferEncoding::Utf8:
    case BufferEncoding::Invalid:
    default:
        return QString::fromUtf8(data);
    }
}

QJSValue Buffer::toJSON()
{
    QJSEngine *engine = qjsEngine(this);
    QJSValue obj = engine->newObject();
    obj.setProperty("type", "Buffer");
    QJSValue data = engine->newArray(m_data.length());
    for (int i = 0; i < m_data.length(); ++i) {
        data.setProperty(i, m_data.at(i));
    }
    obj.setProperty("data", data);
    return obj;
}

bool Buffer::equals(const QJSValue &other)
{
    Buffer *otherBuffer = qobject_cast<Buffer*>(other.toQObject());
    if (!otherBuffer)
        return false;
    return m_data == otherBuffer->m_data;
}

int Buffer::compare(const QJSValue &other)
{
    Buffer *otherBuffer = qobject_cast<Buffer*>(other.toQObject());
    if (!otherBuffer)
        return 0; // Or throw error?
    return m_data.compare(otherBuffer->m_data);
}

void Buffer::copy(const QJSValue &target, int targetStart, int sourceStart, int sourceEnd)
{
    Buffer *targetBuffer = qobject_cast<Buffer*>(target.toQObject());
    if (!targetBuffer)
        return;

    if (sourceEnd == -1)
        sourceEnd = m_data.length();

    int length = sourceEnd - sourceStart;
    if (length <= 0)
        return;

    targetBuffer->m_data.replace(targetStart, length, m_data.mid(sourceStart, length));
}

QJSValue Buffer::slice(int start, int end)
{
    if (end == -1)
        end = m_data.length();

    return qjsEngine(this)->newQObject(new Buffer(m_data.mid(start, end - start)));
}

quint8 Buffer::readUInt8(int offset)
{
    return m_data.at(offset);
}

void Buffer::writeUInt8(quint8 value, int offset)
{
    m_data[offset] = value;
}

Heap::BufferCtor::BufferCtor(QV4::ExecutionContext *scope) :
    QV4::Heap::FunctionObject(scope, QStringLiteral("Buffer"))
{
}

QV4::ReturnedValue BufferCtor::construct(QV4::Managed *m, QV4::CallData *callData)
{
    QV4::ExecutionEngine *v4 = static_cast<QV4::Object *>(m)->engine();
    if (!callData->argc)
        return v4->throwTypeError(QStringLiteral("must start with number, buffer, array or string"));

    QV4::Scope scope(v4);
    QV4::Scoped<Buffer> buffer(scope);

    if (callData->args[0].isNumber()) {
        buffer = v4->memoryManager->alloc<Buffer>(v4, std::max(0., callData->args[0].toInteger()));
    } else if (callData->args[0].asArrayObject()) {
        buffer = v4->memoryManager->alloc<Buffer>(v4, callData->args[0].asArrayObject());
    } else if (callData->args[0].as<Buffer>()) {
        QV4::Scoped<Buffer> other(scope, callData->args[0].as<Buffer>());
        buffer = v4->memoryManager->alloc<Buffer>(v4, other->d()->data);
    } else if (callData->args[0].isString()) {
        BufferEncoding encoding = BufferEncoding::Utf8;
        if (callData->argc > 1) {
            if (!callData->args[1].isString())
                return v4->throwTypeError(QStringLiteral("Encoding must me a string"));

            const QString encStr = callData->args[1].toQString();
            encoding = Buffer::parseEncoding(encStr);
            if (encoding == BufferEncoding::Invalid)
                return v4->throwTypeError(QString("Unknown Encoding: %1").arg(encStr));
        }

        const QByteArray stringData
                = Buffer::decodeString(callData->args[0].toQString(), encoding);
        QTypedArrayData<char> *arrayData = Buffer::fromString(stringData);

        const QTypedArrayDataSlice<char> slice(arrayData);
        arrayData->ref.deref(); // Disown data
        buffer = v4->memoryManager->alloc<Buffer>(v4, slice);
    } else if (callData->args[0].isObject()) {
        QV4::ScopedObject obj(scope, callData->argument(0));
        QV4::ScopedString s(scope);

        // JSON-serialised Buffer
        QV4::ScopedString type(scope, obj->get(s = v4->newString(QStringLiteral("type"))));
        QV4::ScopedArrayObject data(scope, obj->get(s = v4->newString(QStringLiteral("data"))));
        if (!!type && type->toQString() == QStringLiteral("Buffer") && !!data) {
            buffer = v4->memoryManager->alloc<Buffer>(v4, data);
        } else {
            // Array-like objects
            buffer = v4->memoryManager->alloc<Buffer>(v4, obj->getLength());
            QV4::ScopedValue v(scope);
            /// FIXME: Should be buffer->putIndexed()
            for (size_t i = 0; i < obj->getLength(); ++i)
                Buffer::putIndexed(buffer, i, (v = obj->getIndexed(i)));
        }
    } else {
        return v4->throwTypeError(QStringLiteral("must start with number, buffer, array or string"));
    }

    // In case an exception has been thrown in the Buffer constructor
    if (v4->hasException)
        return QV4::Encode::undefined();

    return buffer.asReturnedValue();
}

QV4::ReturnedValue BufferCtor::call(QV4::Managed *that, QV4::CallData *callData)
{
    return construct(that, callData);
}

QV4::ReturnedValue BufferCtor::method_isEncoding(QV4::CallContext *ctx)
{
    NODE_CTX_CALLDATA(ctx);
    return QV4::Encode(callData->argc && callData->args[0].isString()
            && Buffer::isEncoding(callData->args[0].toQString()));
}

QV4::ReturnedValue BufferCtor::method_isBuffer(QV4::CallContext *ctx)
{
    NODE_CTX_CALLDATA(ctx);
    return QV4::Encode(callData->argc && callData->args[0].as<Buffer>());
}

QV4::ReturnedValue BufferCtor::method_byteLength(QV4::CallContext *ctx)
{
    NODE_CTX_CALLDATA(ctx);

    // Special case for 'undefined'
    if (!callData->argc)
        return QV4::Encode(9);

    const BufferEncoding encoding = callData->argc > 1
            ? Buffer::parseEncoding(callData->args[1].toQStringNoThrow())
            : BufferEncoding::Utf8;
    return QV4::Encode(Buffer::byteLength(callData->args[0].toQStringNoThrow(), encoding));
}

// Buffer.concat(list, [totalLength])
QV4::ReturnedValue BufferCtor::method_concat(QV4::CallContext *ctx)
{
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_V4(ctx);

    QV4::Scope scope(v4);
    QV4::ScopedArrayObject list(scope, callData->argument(0));

    if (!list)
        return v4->throwTypeError(QStringLiteral("Usage: Buffer.concat(list[, length])"));

    size_t totalLength;
    if (callData->argc >= 2 && callData->args[1].isNumber()) {
        totalLength = callData->args[1].toNumber();
    } else {
        totalLength = 0;
        QV4::Scoped<Buffer> buf(scope);
        for (size_t i = 0; i < list->getLength(); ++i) {
            buf = list->getIndexed(i);
            if (!buf)
                return v4->throwTypeError(QStringLiteral("list must contain Buffer objects"));
            totalLength += buf->getLength();
        }
    }

    QV4::Scoped<Buffer> buffer(scope, v4->memoryManager->alloc<Buffer>(v4, totalLength));
    if (v4->hasException)
        return QV4::Encode::undefined();

    QV4::Scoped<Buffer> buf(scope);
    for (size_t i = 0, pos = 0; i < list->getLength(); ++i) {
        buf = list->getIndexed(i);
        const size_t bufSize = buf->getLength();

        ::memcpy(buffer->d()->data.data() + pos, buf->d()->data.constData(), bufSize);

        pos += bufSize;
    }

    return buffer.asReturnedValue();
}

QV4::ReturnedValue BufferCtor::method_compare(QV4::CallContext *ctx)
{
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_V4(ctx);

    QV4::Scope scope(ctx);
    QV4::Scoped<Buffer> a(scope, callData->argument(0));
    QV4::Scoped<Buffer> b(scope, callData->argument(1));

    if (!a || !b)
        return v4->throwTypeError(QStringLiteral("Arguments must be Buffers"));

    return QV4::Encode(BufferPrototype::compare(a->d()->data, b->d()->data));
}

void BufferPrototype::init(QV4::ExecutionEngine *v4, QV4::Object *ctor)
{
    QV4::Scope scope(v4);
    QV4::ScopedObject o(scope);

    ctor->defineReadonlyProperty(v4->id_length, QV4::Primitive::fromInt32(1));
    ctor->defineReadonlyProperty(v4->id_prototype, (o = this));
    defineDefaultProperty(QStringLiteral("constructor"), (o = ctor));

    ctor->defineDefaultProperty(QStringLiteral("isEncoding"), BufferCtor::method_isEncoding, 1);
    ctor->defineDefaultProperty(QStringLiteral("isBuffer"), BufferCtor::method_isBuffer, 1);
    ctor->defineDefaultProperty(QStringLiteral("byteLength"), BufferCtor::method_byteLength, 2);
    ctor->defineDefaultProperty(QStringLiteral("concat"), BufferCtor::method_concat, 2);
    ctor->defineDefaultProperty(QStringLiteral("compare"), BufferCtor::method_compare, 2);

    defineDefaultProperty(QStringLiteral("inspect"), method_inspect);

    defineDefaultProperty(QStringLiteral("compare"), method_compare, 1);
    defineDefaultProperty(QStringLiteral("equals"), method_equals, 1);

    defineDefaultProperty(QStringLiteral("copy"), method_copy, 4);
    defineDefaultProperty(QStringLiteral("fill"), method_fill, 3);
    defineDefaultProperty(QStringLiteral("slice"), method_slice, 2);
    defineDefaultProperty(QStringLiteral("write"), method_write, 4);
    defineDefaultProperty(QStringLiteral("toString"), method_toString, 3);
    defineDefaultProperty(QStringLiteral("toJSON"), method_toJSON);

    defineDefaultProperty(QStringLiteral("readInt8"), method_readInteger<qint8>);
    defineDefaultProperty(QStringLiteral("readUInt8"), method_readInteger<quint8>);
    defineDefaultProperty(QStringLiteral("readInt16LE"), method_readInteger<qint16>);
    defineDefaultProperty(QStringLiteral("readUInt16LE"), method_readInteger<quint16>);
    defineDefaultProperty(QStringLiteral("readInt16BE"), method_readInteger<qint16, false>);
    defineDefaultProperty(QStringLiteral("readUInt16BE"), method_readInteger<quint16, false>);
    defineDefaultProperty(QStringLiteral("readInt32LE"), method_readInteger<qint32>);
    defineDefaultProperty(QStringLiteral("readUInt32LE"), method_readInteger<quint32>);
    defineDefaultProperty(QStringLiteral("readInt32BE"), method_readInteger<qint32, false>);
    defineDefaultProperty(QStringLiteral("readUInt32BE"), method_readInteger<quint32, false>);

    defineDefaultProperty(QStringLiteral("readFloatLE"), method_readFloatingPoint<float>);
    defineDefaultProperty(QStringLiteral("readFloatBE"), method_readFloatingPoint<float, false>);
    defineDefaultProperty(QStringLiteral("readDoubleLE"), method_readFloatingPoint<double>);
    defineDefaultProperty(QStringLiteral("readDoubleBE"), method_readFloatingPoint<double, false>);

    defineDefaultProperty(QStringLiteral("writeInt8"), method_writeInteger<qint8>);
    defineDefaultProperty(QStringLiteral("writeUInt8"), method_writeInteger<quint8>);
    defineDefaultProperty(QStringLiteral("writeInt16LE"), method_writeInteger<qint16>);
    defineDefaultProperty(QStringLiteral("writeUInt16LE"), method_writeInteger<quint16>);
    defineDefaultProperty(QStringLiteral("writeInt16BE"), method_writeInteger<qint16, false>);
    defineDefaultProperty(QStringLiteral("writeUInt16BE"), method_writeInteger<quint16, false>);
    defineDefaultProperty(QStringLiteral("writeInt32LE"), method_writeInteger<qint32>);
    defineDefaultProperty(QStringLiteral("writeUInt32LE"), method_writeInteger<quint32>);
    defineDefaultProperty(QStringLiteral("writeInt32BE"), method_writeInteger<qint32, false>);
    defineDefaultProperty(QStringLiteral("writeUInt32BE"), method_writeInteger<quint32, false>);

    defineDefaultProperty(QStringLiteral("writeFloatLE"), method_writeFloatingPoint<float>);
    defineDefaultProperty(QStringLiteral("writeFloatBE"), method_writeFloatingPoint<float, false>);
    defineDefaultProperty(QStringLiteral("writeDoubleLE"), method_writeFloatingPoint<double>);
    defineDefaultProperty(QStringLiteral("writeDoubleBE"), method_writeFloatingPoint<double, false>);

    v4->globalObject()->defineDefaultProperty(QStringLiteral("Buffer"), (o = ctor));
    v4->globalObject()->defineDefaultProperty(QStringLiteral("SlowBuffer"), (o = ctor));
}

int BufferPrototype::compare(const QTypedArrayDataSlice<char> &a, const QTypedArrayDataSlice<char> &b)
{
    const size_t aSize = a.size();
    const size_t bSize = b.size();

    const int result = ::memcmp(a.constData(), b.constData(), std::min(aSize, bSize));
    if (result)
        return QV4::Encode(result > 0 ? 1 : -1);

    if (aSize > bSize)
        return 1;
    else if (aSize < bSize)
        return -1;

    return 0;
}

bool BufferPrototype::checkRange(size_t bufferSize, size_t offset, size_t length)
{
    return offset < kMaxLength
            && length < kMaxLength
            && offset + length < kMaxLength
            && offset + length <= bufferSize;
}

QV4::ReturnedValue BufferPrototype::method_inspect(QV4::CallContext *ctx)
{
    NODE_CTX_SELF(Buffer, ctx);
    NODE_CTX_V4(ctx);

    /// TODO: make it module variable, once 'buffer' becomes a normal module
    const int INSPECT_MAX_BYTES = 50;

    const QByteArray data
            = QByteArray::fromRawData(self->d()->data.data(),
                                      std::min(INSPECT_MAX_BYTES, self->d()->data.size()));
    const QString hex = data.toHex();
    QString bytes;
    int i = 0;
    while (i < hex.length()) {
        if (i > 0)
            bytes += QStringLiteral(" ");
        bytes += hex[i];
        bytes += hex[i + 1];
        i += 2;
    }

    return v4->newString(QString("<Buffer %1>").arg(bytes))->asReturnedValue();
}

QV4::ReturnedValue BufferPrototype::method_compare(QV4::CallContext *ctx)
{
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_SELF(Buffer, ctx);
    NODE_CTX_V4(ctx);

    QV4::Scoped<Buffer> other(scope, callData->argument(0));

    if (!self || !other)
        return v4->throwTypeError(QStringLiteral("Arguments must be Buffers"));

    return QV4::Encode(BufferPrototype::compare(self->d()->data, other->d()->data));
}

QV4::ReturnedValue BufferPrototype::method_equals(QV4::CallContext *ctx)
{
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_SELF(Buffer, ctx);
    NODE_CTX_V4(ctx);

    QV4::Scoped<Buffer> other(scope, callData->argument(0));

    if (!self || !other)
        return v4->throwTypeError(QStringLiteral("Arguments must be Buffers"));

    return QV4::Encode(BufferPrototype::compare(self->d()->data, other->d()->data) == 0);
}

/// TODO: Move somewhere
inline bool isFinite(const QV4::Value &value)
{
    return value.integerCompatible() || std::isfinite(value.toNumber());
}

// buf.write(string, [offset], [length], [encoding])
QV4::ReturnedValue BufferPrototype::method_write(QV4::CallContext *ctx)
{
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_SELF(Buffer, ctx);
    NODE_CTX_V4(ctx);

    if (!callData->argc || !callData->args[0].isString())
        return v4->throwTypeError(QStringLiteral("Argument must be a string"));

    const QString string = callData->args[0].toQString();

    // Buffer#write(string);
    BufferEncoding encoding = BufferEncoding::Utf8;
    QString encodingStr;
    int length = self->d()->data.size();
    int offset = 0;

    // Buffer#write(string, encoding)
    if (callData->argc == 2 && callData->args[1].isString()) {
        encodingStr = callData->args[1].toQString();
    // Buffer#write(string, offset[, length][, encoding])
    } else if (callData->argc > 1 && isFinite(callData->args[1])) {
        offset = callData->args[1].toInt32();

        if (callData->argc > 2) {
            if (isFinite(callData->args[2])) {
                length = callData->args[2].toInt32();
                if (callData->argc > 3)
                    encodingStr = callData->args[3].toQStringNoThrow();
            } else {
                encodingStr = callData->args[2].toQStringNoThrow();
            }
        }
    }

    if (length < 0 || offset < 0 || offset >= self->d()->data.size())
        return v4->throwRangeError(QStringLiteral("attempt to write outside buffer bounds"));

    if (!encodingStr.isEmpty())
        encoding = Buffer::parseEncoding(encodingStr);

    if (encoding == BufferEncoding::Invalid)
        return v4->throwTypeError(QString("Unknown encoding: %1").arg(encodingStr));

    if (string.isEmpty())
        return QV4::Encode(0);

    if (offset + length > self->d()->data.size())
        length = self->d()->data.size() - offset;

    const QByteArray stringData = Buffer::decodeString(string, encoding, length);

    ::memcpy(self->d()->data.data() + offset, stringData.constData(), stringData.size());

    return QV4::Encode(stringData.size());
}

// toString([encoding], [start], [end])
QV4::ReturnedValue BufferPrototype::method_toString(QV4::CallContext *ctx)
{
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_SELF(Buffer, ctx);
    NODE_CTX_V4(ctx);

    BufferEncoding encoding = BufferEncoding::Utf8;
    if (callData->argc) {
        const QString encodingStr = callData->args[0].toQStringNoThrow();
        encoding = Buffer::parseEncoding(encodingStr);
        if (encoding == BufferEncoding::Invalid)
            return v4->throwTypeError(QString("Unknown encoding: %1").arg(encodingStr));
    }

    const int dataSize = self->d()->data.size();
    int start = callData->argc > 1
            ? std::min(callData->args[1].toInt32(), dataSize) : 0;
    int end = callData->argc > 2 && !callData->args[2].isUndefined()
            ? std::min(callData->args[2].toInt32(), dataSize) : dataSize;

    if (start < 0)
        start = 0;
    if (end > dataSize)
        end = dataSize;
    if (end <= start)
        return QV4::ScopedString(scope, v4->newString()).asReturnedValue();

    const char *startPtr = self->d()->data.data() + start;
    const int size = end - start;

    const QByteArray data = QByteArray::fromRawData(startPtr, size);
    QString str;

    switch (encoding) {
    case BufferEncoding::Ascii:
    case BufferEncoding::Binary:
    case BufferEncoding::Raw: {
        // Node.js just masks off the highest bit
        for (int i = 0; i < data.size(); ++i)
            str.append(data[i] & 0x7f);
        break;
    }
    case BufferEncoding::Base64:
        str = data.toBase64();
        break;
    case BufferEncoding::Hex:
        str = data.toHex();
        break;
    case BufferEncoding::Ucs2:
    case BufferEncoding::Utf16le:
        str = QString::fromUtf16(reinterpret_cast<const ushort *>(startPtr), size >> 1);
        break;
    case BufferEncoding::Utf8:
        str = QString::fromUtf8(data);
        break;
    case BufferEncoding::Invalid:
        // Should never happen
        break;
    }

    return v4->newString(str)->asReturnedValue();
}

QV4::ReturnedValue BufferPrototype::method_toJSON(QV4::CallContext *ctx)
{
    NODE_CTX_SELF(Buffer, ctx);
    NODE_CTX_V4(ctx);

    QJsonObject json;
    json.insert(QStringLiteral("type"), QStringLiteral("Buffer"));

    QJsonArray data;
    for (int i = 0; i < self->d()->data.size(); ++i)
        data.append(self->d()->data[i]);

    json.insert(QStringLiteral("data"), data);
    return QV4::JsonObject::fromJsonObject(v4, json);
}

// copy(targetBuffer, [targetStart], [sourceStart], [sourceEnd])
QV4::ReturnedValue BufferPrototype::method_copy(QV4::CallContext *ctx)
{
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_SELF(Buffer, ctx);
    NODE_CTX_V4(ctx);

    QV4::Scoped<Buffer> target(scope, callData->argument(0));
    if (!target)
        return v4->throwTypeError(QStringLiteral("copy: First arg should be a Buffer"));

    size_t targetStart = 0;
    size_t sourceStart = 0;
    size_t sourceEnd = self->getLength();

    if (callData->argc > 1) {
        if (!callData->args[1].isNumber())
            return v4->throwTypeError(QStringLiteral("Bad argument"));
        if (callData->args[1].toInt32() < 0)
            return v4->throwRangeError(QStringLiteral("Out of range index"));

        targetStart = callData->args[1].toInt32();
    }

    if (callData->argc > 2) {
        if (!callData->args[2].isNumber())
            return v4->throwTypeError(QStringLiteral("Bad argument"));
        if (callData->args[2].toInt32() < 0)
            return v4->throwRangeError(QStringLiteral("Out of range index"));
        sourceStart = callData->args[2].toInt32();
    }

    if (callData->argc > 3) {
        if (!callData->args[3].isNumber())
            return v4->throwTypeError(QStringLiteral("Bad argument"));
        if (callData->args[3].toInt32() < 0)
            return v4->throwRangeError(QStringLiteral("Out of range index"));
        sourceEnd = callData->args[3].toInt32();
    }

    // Copy zero bytes, we're done
    if (targetStart >= target->getLength() || sourceStart >= sourceEnd)
        return QV4::Encode(0);

    if (sourceStart > self->getLength())
        return v4->throwRangeError(QStringLiteral("copy: Out of range index"));

    const size_t targetLength = target->getLength();
    if (sourceEnd - sourceStart > targetLength - targetStart)
        sourceEnd = sourceStart + targetLength - targetStart;
    size_t to_copy = std::min(std::min(sourceEnd - sourceStart, targetLength - targetStart),
                          self->getLength() - sourceStart);

    ::memmove(target->d()->data.data() + targetStart, self->d()->data.constData() + sourceStart, to_copy);

    return QV4::Primitive::fromUInt32(to_copy).asReturnedValue();
}

// fill(value, [offset], [end])
QV4::ReturnedValue BufferPrototype::method_fill(QV4::CallContext *ctx)
{
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_SELF(Buffer, ctx);
    NODE_CTX_V4(ctx);

    /// TODO: SLICE_START_END (https://github.com/joyent/node/blob/master/src/node_buffer.cc#L52)

    int offset = 0;
    int end = self->d()->data.size();

    if (!callData->argc)
        return self.asReturnedValue();

    if (callData->argc > 1) {
        if (!callData->args[1].isNumber())
            return v4->throwTypeError(QStringLiteral("Bad argument"));
        offset = callData->args[1].toInt32();
        if (offset < 0)
            return v4->throwRangeError(QStringLiteral("Out of range index"));
    }

    if (callData->argc > 2) {
        if (!callData->args[2].isNumber())
            return v4->throwTypeError(QStringLiteral("Bad argument"));
        end = callData->args[2].toInt32();
        if (end < 0)
            return v4->throwRangeError(QStringLiteral("Out of range index"));
    }

    const int length = end - offset;
    char * const startPtr = self->d()->data.data() + offset;

    if (callData->args[0].isNumber()) {
        const quint8 value = callData->args[0].toUInt32() & 0xff;
        ::memset(startPtr, value, length);
        return self.asReturnedValue();
    }

    if (!callData->args[0].isString())
        return v4->throwTypeError(QStringLiteral("fill: value is not a number"));

    const QByteArray value = callData->args[0].toQString().toUtf8();

    // optimize single ascii character case
    if (value.size() == 1) {
        ::memset(startPtr, value.at(0), length);
        return self.asReturnedValue();
    }

    int in_there = value.size();
    char * ptr = startPtr + value.size();
    ::memcpy(startPtr, value.constData(), std::min(value.size(), length));
    if (value.size() >= length)
        return self.asReturnedValue();

    while (in_there < length - in_there) {
        ::memcpy(ptr, startPtr, in_there);
        ptr += in_there;
        in_there *= 2;
    }

    if (in_there < length)
        ::memcpy(ptr, startPtr, length - in_there);

    return self.asReturnedValue();
}

// slice([start], [end])
QV4::ReturnedValue BufferPrototype::method_slice(QV4::CallContext *ctx)
{
    NODE_CTX_V4(ctx);
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_SELF(Buffer, ctx);

    if (!self)
        return v4->throwTypeError();

    const int dataSize = self->d()->data.size();

    int start = callData->argc > 0 ? callData->args[0].toInt32() : 0;
    int end = callData->argc < 2 || callData->args[1].isUndefined()
            ? dataSize : callData->args[1].toInt32();

    if (start < 0)
        start = std::max(dataSize + start, 0);
    else if (start > dataSize)
        start = dataSize;

    if (end < 0)
        end = std::max(dataSize + end, 0);
    else if (end > dataSize)
        end = dataSize;

    if (end < start)
        end = start;

    QTypedArrayDataSlice<char> slice(self->d()->data, start, end - start);
    QV4::Scoped<Buffer> newBuffer(scope, v4->memoryManager->alloc<Buffer>(v4, slice));
    return newBuffer.asReturnedValue();
}

template <typename T, bool LE>
QV4::ReturnedValue BufferPrototype::method_readInteger(QV4::CallContext *ctx)
{
    NODE_CTX_V4(ctx);
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_SELF(Buffer, ctx);

    if (!self)
        return v4->throwTypeError();

    const size_t offset = callData->argc && callData->args[0].isNumber()
            ? callData->args[0].toNumber() : 0;

    if (!checkRange(self->d()->data.size(), offset, sizeof(T)))
        return v4->throwRangeError(QStringLiteral("index out of range"));

    const uchar *data = reinterpret_cast<const uchar *>(self->d()->data.constData() + offset);

    if (LE)
        return QV4::Encode(qFromLittleEndian<T>(data));
    else
        return QV4::Encode(qFromBigEndian<T>(data));
}

template <typename T, bool LE>
QV4::ReturnedValue BufferPrototype::method_readFloatingPoint(QV4::CallContext *ctx)
{
    NODE_CTX_V4(ctx);
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_SELF(Buffer, ctx);

    if (!self)
        return v4->throwTypeError();

    const size_t offset = callData->argc && callData->args[0].isNumber()
            ? callData->args[0].toNumber() : 0;

    if (!checkRange(self->d()->data.size(), offset, sizeof(T)))
        return v4->throwRangeError(QStringLiteral("index out of range"));

    const uchar *data = reinterpret_cast<const uchar *>(self->d()->data.constData() + offset);

    /// NOTE: Workaround for missing float and double support in QtEndian
    if (sizeof(T) == 4) {
        quint32 value = LE ? qFromLittleEndian<quint32>(data) : qFromBigEndian<quint32>(data);
        return QV4::Encode(*reinterpret_cast<float *>(&value));
    } else {
        quint64 value = LE ? qFromLittleEndian<quint64>(data) : qFromBigEndian<quint64>(data);
        return QV4::Encode(*reinterpret_cast<double *>(&value));
    }
}

template <typename T, bool LE>
QV4::ReturnedValue BufferPrototype::method_writeInteger(QV4::CallContext *ctx)
{
    NODE_CTX_V4(ctx);
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_SELF(Buffer, ctx);

    if (!self)
        return v4->throwTypeError();

    // Node.js assumes that the value is 0 if nothing is specified
    /// TODO: Probably it's better to throw an error
    /// FIXME: QV4::Value::isInteger() should be used instead of isNumber()
    const double value = (callData->argc && callData->args[0].isNumber())
            ? callData->args[0].toNumber()
            : 0;

    if (value > std::numeric_limits<T>::max() || value < std::numeric_limits<T>::min())
        return v4->throwRangeError(QStringLiteral("value is out of bounds"));

    const size_t offset = callData->argc > 1 && callData->args[1].isNumber()
            ? callData->args[1].toNumber() : 0;

    if (!checkRange(self->d()->data.size(), offset, sizeof(T)))
        return v4->throwRangeError(QStringLiteral("index out of range"));

    const T src = static_cast<T>(value);
    uchar *dst = reinterpret_cast<uchar *>(self->d()->data.data() + offset);

    if (LE)
        qToLittleEndian<T>(src, dst);
    else
        qToBigEndian<T>(src, dst);

    return QV4::Encode(static_cast<uint>(offset + sizeof(T)));
}

template <typename T, bool LE>
QV4::ReturnedValue BufferPrototype::method_writeFloatingPoint(QV4::CallContext *ctx)
{
    NODE_CTX_V4(ctx);
    NODE_CTX_CALLDATA(ctx);
    NODE_CTX_SELF(Buffer, ctx);

    if (!self)
        return v4->throwTypeError();

    // Node.js assumes that the value is 0 if nothing is specified
    /// TODO: Probably it's better to throw an error
    const double value = (callData->argc && callData->args[0].isNumber())
            ? callData->args[0].toNumber()
            : 0;

    if (value < std::numeric_limits<T>::lowest() || value > std::numeric_limits<T>::max())
        return v4->throwRangeError(QStringLiteral("value is out of bounds"));

    const size_t offset = callData->argc > 1 && callData->args[1].isNumber()
            ? callData->args[1].toNumber() : 0;

    if (!checkRange(self->d()->data.size(), offset, sizeof(T)))
        return v4->throwRangeError(QStringLiteral("index out of range"));

    const T src = static_cast<T>(value);
    uchar *dst = reinterpret_cast<uchar *>(self->d()->data.data() + offset);

    /// NOTE: Workaround for missing float and double support in QtEndian
    if (sizeof(T) == 4) {
        if (LE)
            qToLittleEndian<quint32>(*reinterpret_cast<const quint32 *>(&src), dst);
        else
            qToBigEndian<quint32>(*reinterpret_cast<const quint32 *>(&src), dst);
    } else {
        if (LE)
            qToLittleEndian<quint64>(*reinterpret_cast<const quint64 *>(&src), dst);
        else
            qToBigEndian<quint64>(*reinterpret_cast<const quint64 *>(&src), dst);
    }

    return QV4::Encode(static_cast<uint>(offset + sizeof(T)));
}
