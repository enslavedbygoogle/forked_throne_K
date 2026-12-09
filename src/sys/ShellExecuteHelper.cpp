#include "include/sys/ShellExecuteHelper.h"

#include <QProcess>
#include <QUrl>

#ifdef Q_OS_WIN
#include <windows.h>
#undef SetPort
#include <shlobj.h>
#include <shlwapi.h>
#include <exdisp.h>
#include <comdef.h>
#include <thread>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")

namespace {
    bool isProcessElevated() {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
            return false;
        }
        TOKEN_ELEVATION elevation{};
        DWORD size = sizeof(elevation);
        const bool ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
        CloseHandle(token);
        return ok && elevation.TokenIsElevated != 0;
    }

    bool openViaExplorerSta(const QString &target) {
        bool result = false;
        std::thread worker([&]() {
            const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            if (FAILED(hrInit) && hrInit != RPC_E_CHANGED_MODE) {
                return;
            }
            IShellWindows *psw = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&psw))) && psw) {
                HWND hwnd = nullptr;
                IDispatch *pdisp = nullptr;
                VARIANT vEmpty;
                VariantInit(&vEmpty);
                if (SUCCEEDED(psw->FindWindowSW(&vEmpty, &vEmpty, SWC_DESKTOP, reinterpret_cast<long *>(&hwnd), SWFO_NEEDDISPATCH, &pdisp)) && pdisp) {
                    IShellBrowser *psb = nullptr;
                    IServiceProvider *psp = nullptr;
                    if (SUCCEEDED(pdisp->QueryInterface(IID_PPV_ARGS(&psp))) && psp) {
                        if (SUCCEEDED(psp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&psb))) && psb) {
                            IShellView *psv = nullptr;
                            if (SUCCEEDED(psb->QueryActiveShellView(&psv)) && psv) {
                                IDispatch *pdispView = nullptr;
                                if (SUCCEEDED(psv->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&pdispView))) && pdispView) {
                                    IShellFolderViewDual *pfvd = nullptr;
                                    if (SUCCEEDED(pdispView->QueryInterface(IID_PPV_ARGS(&pfvd))) && pfvd) {
                                        IDispatch *pdispApp = nullptr;
                                        if (SUCCEEDED(pfvd->get_Application(&pdispApp)) && pdispApp) {
                                            IShellDispatch2 *psd = nullptr;
                                            if (SUCCEEDED(pdispApp->QueryInterface(IID_PPV_ARGS(&psd))) && psd) {
                                                BSTR bstrFile = SysAllocString(reinterpret_cast<const OLECHAR *>(target.utf16()));
                                                VARIANT vArgs, vDir, vOp, vShow;
                                                VariantInit(&vArgs);
                                                VariantInit(&vDir);
                                                VariantInit(&vOp);
                                                VariantInit(&vShow);
                                                vOp.vt = VT_BSTR;
                                                vOp.bstrVal = SysAllocString(L"open");
                                                vShow.vt = VT_I4;
                                                vShow.lVal = SW_SHOWNORMAL;
                                                if (SUCCEEDED(psd->ShellExecute(bstrFile, vArgs, vDir, vOp, vShow))) {
                                                    result = true;
                                                }
                                                SysFreeString(vOp.bstrVal);
                                                SysFreeString(bstrFile);
                                                psd->Release();
                                            }
                                            pdispApp->Release();
                                        }
                                        pfvd->Release();
                                    }
                                    pdispView->Release();
                                }
                                psv->Release();
                            }
                            psb->Release();
                        }
                        psp->Release();
                    }
                    pdisp->Release();
                }
                psw->Release();
            }
            if (SUCCEEDED(hrInit)) {
                CoUninitialize();
            }
        });
        worker.join();
        return result;
    }
}
#endif

namespace Sys {
    bool OpenExternalUrl(const QUrl &url) {
        if (!url.isValid() || url.isEmpty()) {
            return false;
        }
        const QString target = url.isLocalFile() ? url.toLocalFile() : url.toString();
#ifdef Q_OS_WIN
        if (isProcessElevated()) {
            return openViaExplorerSta(target);
        }
        const HINSTANCE res = ShellExecuteW(
            nullptr, L"open",
            reinterpret_cast<const wchar_t *>(target.utf16()),
            nullptr, nullptr, SW_SHOWNORMAL);
        return reinterpret_cast<INT_PTR>(res) > 32;
#elif defined(Q_OS_MAC)
        return QProcess::startDetached("open", {target});
#else
        return QProcess::startDetached("xdg-open", {target});
#endif
    }
}
