"""The Office add-in (Windows/officeaddin) on a real Windows without Office (.github/workflows/windows-ui.yml): Feather PDF
registers it for the user (--office-addin on), the registry is read back, then the add-in is loaded as Office loads
it (COM, by its class id) and driven as Office drives it (OnConnection, GetCustomUI, the button's OnCreatePdf), with
Python objects playing Word, Excel and PowerPoint. Checked: the button in the ribbon, the PDF asked of each program
with the right format next to the document (or in Documents for a new one), "replace it?" answered No making
"Name (2).pdf", the PDF opened in Feather PDF, a message when no document is open; then off again. The 32-bit add-in
is loaded by a 32-bit PowerShell. Usage: officecheck.py APP-FOLDER"""
import os, subprocess, sys, tempfile, winreg
import pythoncom, win32api
import win32com.server.util as su

app_dir = os.path.abspath(sys.argv[1])
exe = os.path.join(app_dir, "FeatherPDF.exe")
CLSID = "{7A1E6F3C-5B2D-4C8A-9E41-3F6D2B8C9A17}"
fails = 0
def check(what, ok):
    global fails
    print(("  ok   " if ok else "  FAIL ") + what, flush=True)
    fails += 0 if ok else 1

def feather(*args):
    return subprocess.run([exe, *args], timeout=60).returncode

def reg(path, name=None, view=winreg.KEY_WOW64_64KEY):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, path, 0, winreg.KEY_READ | view) as k:
            return winreg.QueryValueEx(k, name or "")[0]
    except OSError:
        return None

def setenv(name, value):
    os.environ[name] = value
    win32api.SetEnvironmentVariable(name, value)

# ---- registered by Feather PDF ----
report = os.path.join(tempfile.gettempdir(), "office-addin.txt")
feather("--office-addin", "on", report)
rep = open(report, encoding="utf-8").read()
print("  note " + rep.replace("\n", "; "), flush=True)
dll64 = os.path.join(app_dir, "FeatherPDFOffice64.dll")
check("registered: on, up to date, the 64-bit add-in (no Office here: 64-bit Windows)", "on 1" in rep and "up to date 1" in rep and "FeatherPDFOffice64.dll" in rep)
check("the class points at the add-in, in both registry views",
      (reg(rf"Software\Classes\CLSID\{CLSID}\InprocServer32") or "").lower() == dll64.lower() and
      (reg(rf"Software\Classes\CLSID\{CLSID}\InprocServer32", None, winreg.KEY_WOW64_32KEY) or "").lower() == dll64.lower() and
      reg(rf"Software\Classes\CLSID\{CLSID}\InprocServer32", "ThreadingModel") == "Apartment")
for prog in ("Word", "Excel", "PowerPoint"):
    check(f"{prog} loads it when it starts (LoadBehavior 3)", reg(rf"Software\Microsoft\Office\{prog}\Addins\FeatherPDF.OfficeAddin", "LoadBehavior") == 3)

# ---- a fake Office ----
work = tempfile.mkdtemp(prefix="officecheck-")
log = os.path.join(work, "log.txt")
setenv("FEATHER_OFFICE_TEST_LOG", log)
PDF = b"%PDF-1.4\n1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj 2 0 obj<</Type/Pages/Kids[]/Count 0>>endobj\ntrailer<</Root 1 0 R>>\n%%EOF\n"

class Doc:
    _public_methods_ = ["ExportAsFixedFormat", "SaveCopyAs", "SaveAs"]
    _public_attrs_ = ["Path", "Name"]
    _readonly_attrs_ = ["Path", "Name"]
    def __init__(self, path, name):
        self.Path, self.Name, self.calls = path, name, []
    def _write(self, path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f: f.write(PDF)
    def ExportAsFixedFormat(self, *a):
        self.calls.append(("ExportAsFixedFormat",) + tuple(a))
        self._write(a[0] if isinstance(a[0], str) else a[1])   # Word: the file first; Excel: the type first
    def SaveCopyAs(self, *a):
        self.calls.append(("SaveCopyAs",) + tuple(a)); self._write(a[0])
    def SaveAs(self, *a):
        self.calls.append(("SaveAs",) + tuple(a)); self._write(a[0])

class App:
    _public_methods_ = []
    _public_attrs_ = ["Name", "ActiveDocument", "ActiveWorkbook", "ActivePresentation"]
    _readonly_attrs_ = _public_attrs_
    def __init__(self, name, attr, doc):
        self.Name = name
        self.ActiveDocument = self.ActiveWorkbook = self.ActivePresentation = None
        if doc is not None: setattr(self, attr, su.wrap(doc))

def log_lines():
    if not os.path.exists(log): return []
    return open(log, "rb").read().decode("utf-16-le").splitlines()

def click(app):
    """Office's own steps: the add-in made, connected, asked for its ribbon, its button clicked, disconnected."""
    addin = pythoncom.CoCreateInstance(CLSID, None, pythoncom.CLSCTX_INPROC_SERVER, pythoncom.IID_IDispatch)
    addin.Invoke(1, 0, pythoncom.DISPATCH_METHOD, False, su.wrap(app), 0, None, None)            # OnConnection
    ribbon = addin.Invoke(1, 0, pythoncom.DISPATCH_METHOD, True, "Microsoft.Word.Document")       # GetCustomUI
    button = addin.GetIDsOfNames("OnCreatePdf")
    if os.path.exists(log): os.remove(log)
    addin.Invoke(button, 0, pythoncom.DISPATCH_METHOD, False, None)                               # the button
    addin.Invoke(2, 0, pythoncom.DISPATCH_METHOD, False, 0, None)                                 # OnDisconnection
    return ribbon, log_lines()

folder = os.path.join(work, "docs"); os.makedirs(folder)
word = Doc(folder, "Report.docx")
ribbon, lines = click(App("Microsoft Word", "ActiveDocument", word))
check("the ribbon: a Create PDF button in the Home tab", 'idMso="TabHome"' in ribbon and 'onAction="OnCreatePdf"' in ribbon and "Create PDF" in ribbon)
want = os.path.join(folder, "Report.pdf")
check(f"Word: the PDF exported next to the document, as PDF ({word.calls[:1]})",
      len(word.calls) == 1 and word.calls[0][0] == "ExportAsFixedFormat" and word.calls[0][1].lower() == want.lower() and word.calls[0][2] == 17)
check(f"Word: the PDF opened in Feather PDF ({lines})", lines == ["open " + want])

setenv("FEATHER_OFFICE_TEST_ANSWER", "7")   # "Report.pdf is already there": No, keep it
word2 = Doc(folder, "Report.docx")
_, lines = click(App("Microsoft Word", "ActiveDocument", word2))
want2 = os.path.join(folder, "Report (2).pdf")
check(f"a PDF of that name already there, kept: the new one is \"Report (2).pdf\" ({lines})", lines == ["open " + want2] and word2.calls[0][1].lower() == want2.lower())
setenv("FEATHER_OFFICE_TEST_ANSWER", "2")   # Cancel
word3 = Doc(folder, "Report.docx")
_, lines = click(App("Microsoft Word", "ActiveDocument", word3))
check("Cancel: nothing made, nothing opened", word3.calls == [] and lines == [])
os.environ.pop("FEATHER_OFFICE_TEST_ANSWER"); win32api.SetEnvironmentVariable("FEATHER_OFFICE_TEST_ANSWER", None)

book = Doc(folder, "Budget.xlsx")
_, lines = click(App("Microsoft Excel", "ActiveWorkbook", book))
want = os.path.join(folder, "Budget.pdf")
check(f"Excel: the workbook exported as PDF ({book.calls[:1]})", len(book.calls) == 1 and book.calls[0][:3] == ("ExportAsFixedFormat", 0, want) and lines == ["open " + want])

deck = Doc(folder, "Talk.pptx")
_, lines = click(App("Microsoft PowerPoint", "ActivePresentation", deck))
want = os.path.join(folder, "Talk.pdf")
check(f"PowerPoint: a PDF copy, the presentation itself untouched ({deck.calls[:1]})", deck.calls[:1] == [("SaveCopyAs", want, 32)] and lines == ["open " + want])

new = Doc("", "Document1")
_, lines = click(App("Microsoft Word", "ActiveDocument", new))
docs = win32api.ExpandEnvironmentStrings(r"%USERPROFILE%\Documents")
check(f"a document never saved: its PDF in Documents ({lines})", len(lines) == 1 and lines[0].lower().startswith("open ") and lines[0].lower().endswith(r"\document1.pdf"))
for l in lines:
    p = l[5:]
    if os.path.exists(p) and p.lower().endswith(r"\document1.pdf"): os.remove(p)

_, lines = click(App("Microsoft Excel", "ActiveWorkbook", None))
check(f"no workbook open: says so ({lines})", len(lines) == 1 and lines[0].startswith("message Open a workbook first"))

# ---- the 32-bit add-in, for 32-bit Office: it loads, and gives its class factory ----
ps32 = os.path.expandvars(r"%WINDIR%\SysWOW64\WindowsPowerShell\v1.0\powershell.exe")
script = r'''
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
public static class N { [DllImport("kernel32", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr LoadLibrary(string p);
  [DllImport("kernel32", CharSet=CharSet.Ansi)] public static extern IntPtr GetProcAddress(IntPtr h, string n); }
"@
$h = [N]::LoadLibrary("%s"); $f = [N]::GetProcAddress($h, "DllGetClassObject"); $u = [N]::GetProcAddress($h, "DllCanUnloadNow")
Write-Output ("bits " + [IntPtr]::Size * 8 + " loaded " + ($h -ne [IntPtr]::Zero) + " exports " + ($f -ne [IntPtr]::Zero -and $u -ne [IntPtr]::Zero))
''' % os.path.join(app_dir, "FeatherPDFOffice32.dll")
out = subprocess.run([ps32, "-NoProfile", "-Command", script], capture_output=True, text=True, timeout=120).stdout.strip()
print("  note " + out, flush=True)
check("the 32-bit add-in loads in a 32-bit program and has its entry points", "bits 32 loaded True exports True" in out)

# ---- off again (as Settings does): out of the three programs, and remembered ----
feather("--office-addin", "off", report)
rep = open(report, encoding="utf-8").read()
check("turned off: out of Word, Excel and PowerPoint, the class gone, remembered",
      "on 0" in rep and "turned off 1" in rep and reg(rf"Software\Microsoft\Office\Word\Addins\FeatherPDF.OfficeAddin", "LoadBehavior") is None and
      reg(rf"Software\Classes\CLSID\{CLSID}\InprocServer32") is None)
feather("--office-addin", "keep", report)
check("and Feather PDF starting does not turn it on again", "on 0" in open(report, encoding="utf-8").read())
feather("--office-addin", "on", report)
check("on again from Settings", "on 1" in open(report, encoding="utf-8").read())

print("ALL PASSED" if fails == 0 else f"{fails} FAILED", flush=True)
sys.exit(1 if fails else 0)
