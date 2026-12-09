#pragma once

class QUrl;

namespace Sys {
    // Opens an external URL or local folder/file.
    // On Windows when elevated, uses Explorer's unelevated shell token via
    // IShellDispatch2::ShellExecute on an STA thread so browsers/tools do not
    // inherit Administrator privileges.
    bool OpenExternalUrl(const QUrl &url);
}
