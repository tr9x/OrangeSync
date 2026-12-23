#pragma once

#include <QString>
#include <QStringList>

// Commands a second launch of the program sends to the running instance over the local socket:
// one line per command, "verb<TAB>argument".
namespace Ipc {

struct Command
{
    enum class Kind { Show, SyncPath, SyncProfile, ShowLog };
    Kind kind = Kind::Show;
    QString argument;
};

QByteArray encode(const Command& c);
// Unknown or incomplete lines are ignored.
QList<Command> decode(const QByteArray& data);

} // namespace Ipc
