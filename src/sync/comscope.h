#ifndef COMSCOPE_H
#define COMSCOPE_H

#include <QtGlobal>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace FolderSync::detail {

// COM for the Recycle Bin, once for the whole job (a pool thread).
class ComScope
{
public:
#ifdef Q_OS_WIN
    ComScope() : m_init(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {}
    ~ComScope()
    {
        if (SUCCEEDED(m_init)) {
            CoUninitialize();
        }
    }

private:
    HRESULT m_init;
#endif
};

} // namespace FolderSync::detail

#endif // COMSCOPE_H
