#include "thread.h"

namespace KStream::Mail
{

QStringList Thread::senders() const
{
    QStringList names;
    for (const auto &message : messages) {
        const QString name = message.from.displayName();
        if (!names.contains(name)) {
            names.append(name);
        }
    }
    return names;
}

}
