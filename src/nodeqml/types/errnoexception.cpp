#include "errnoexception.h"

using namespace NodeQml;

ErrnoExceptionObject::ErrnoExceptionObject(const QString &message, int errorNo, const QString &syscall, const QString &path, QObject *parent) :
    QObject(parent),
    m_message(message),
    m_errno(errorNo),
    m_syscall(syscall),
    m_path(path)
{
}

QString ErrnoExceptionObject::message() const
{
    return m_message;
}

int ErrnoExceptionObject::errorNumber() const
{
    return m_errno;
}

QString ErrnoExceptionObject::syscall() const
{
    return m_syscall;
}

QString ErrnoExceptionObject::path() const
{
    return m_path;
}
