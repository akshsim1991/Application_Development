// Asking Windows to confirm that it is really you (Windows Hello face / fingerprint / PIN) with the Windows API UserConsentVerifier.
// It is called through the Windows PowerShell that ships with Windows, as OCR is: Windows shows its own sign-in window, and this program
// never sees a password, PIN or biometric data - it only learns "verified" or not. Nothing is sent anywhere.
#include "app.h"
#include <process.h>

static const char* AUTH_SCRIPT = R"PS(
param([string]$Mode,[string]$Message,[string]$Out)
$ErrorActionPreference = 'Stop'
function Done($s) { [IO.File]::WriteAllText($Out, $s, (New-Object Text.UTF8Encoding($false))); exit 0 }
try {
  Add-Type -AssemblyName System.Runtime.WindowsRuntime
  $null = [Windows.Security.Credentials.UI.UserConsentVerifier,Windows.Security.Credentials.UI,ContentType=WindowsRuntime]
  $asTask = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' })[0]
  function Await($op, $type) { $m = $asTask.MakeGenericMethod($type); $t = $m.Invoke($null, @($op)); $t.Wait(-1) | Out-Null; $t.Result }
  $avail = Await ([Windows.Security.Credentials.UI.UserConsentVerifier]::CheckAvailabilityAsync()) ([Windows.Security.Credentials.UI.UserConsentVerifierAvailability])
  if ($Mode -eq 'check') { if ([string]$avail -eq 'Available') { Done 'OK' } else { Done ('UNAVAILABLE:' + [string]$avail) } }
  if ([string]$avail -ne 'Available') { Done ('UNAVAILABLE:' + [string]$avail) }
  $res = Await ([Windows.Security.Credentials.UI.UserConsentVerifier]::RequestVerificationAsync($Message)) ([Windows.Security.Credentials.UI.UserConsentVerificationResult])
  if ([string]$res -eq 'Verified') { Done 'OK' }
  if ([string]$res -eq 'Canceled') { Done 'CANCELED' }
  Done ('FAILED:' + [string]$res)
} catch { Done ('ERROR:' + $_.Exception.Message) }
)PS";

static bool WriteAuthScript(std::wstring& path) {
    path = JoinPath(g_store.dataRoot, L"auth.ps1");
    std::string cur;
    if (ReadFileBytes(path, cur) && cur == AUTH_SCRIPT) return true;
    return WriteFileAtomic(path, AUTH_SCRIPT, strlen(AUTH_SCRIPT));
}

// Runs the script and waits for it (with the window still answering messages, so the program does not look frozen).
static AuthResult RunAuth(HWND parent, const wchar_t* mode, const std::wstring& message, std::wstring& detail) {
    std::wstring script;
    if (!WriteAuthScript(script)) { detail = L"The helper could not be written."; return AUTH_ERROR; }
    std::wstring out = JoinPath(g_store.dataRoot, L"auth-" + std::to_wstring(GetTickCount64()) + L".out");
    std::wstring safeMsg;
    for (wchar_t c : message) safeMsg += (c == L'"' ? L' ' : c);
    std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + script + L"\" -Mode " + mode + L" -Message \"" + safeMsg + L"\" -Out \"" + out + L"\"";
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) { detail = L"Windows PowerShell could not be started."; return AUTH_ERROR; }
    DWORD start = GetTickCount();
    if (parent) EnableWindow(parent, FALSE);
    for (;;) {
        DWORD r = MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, 200, QS_ALLINPUT);
        if (r == WAIT_OBJECT_0) break;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        if (GetTickCount() - start > 180000) { TerminateProcess(pi.hProcess, 1); break; }
    }
    if (parent) EnableWindow(parent, TRUE);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::string raw;
    ReadFileBytes(out, raw);
    DeleteFileW(out.c_str());
    std::wstring text = core::Trim(core::FromUtf8(raw));
    if (text == L"OK") return AUTH_OK;
    if (text == L"CANCELED") return AUTH_CANCELED;
    if (core::StartsWith(text, L"UNAVAILABLE:")) { detail = text.substr(12); return AUTH_UNAVAILABLE; }
    detail = text.empty() ? L"No answer from Windows." : text;
    return AUTH_ERROR;
}

AuthResult AuthCheckAvailable(HWND parent, std::wstring& detail) { return RunAuth(parent, L"check", L"", detail); }
AuthResult AuthConfirm(HWND parent, const std::wstring& message, std::wstring& detail) { return RunAuth(parent, L"verify", message, detail); }

std::wstring AuthExplain(AuthResult r, const std::wstring& detail) {
    switch (r) {
    case AUTH_OK: return L"";
    case AUTH_CANCELED: return T(L"The confirmation was cancelled.");
    case AUTH_UNAVAILABLE:
        return std::wstring(T(L"Windows Hello (a PIN, face or fingerprint) is not set up on this PC, so Windows can not confirm it is you.")) + L"\n\n" +
               T(L"Set one up in Windows Settings > Accounts > Sign-in options, then try again.") + (detail.empty() ? L"" : L"\n(" + detail + L")");
    default: return std::wstring(T(L"Windows could not confirm it is you.")) + (detail.empty() ? L"" : L"\n(" + detail + L")");
    }
}
