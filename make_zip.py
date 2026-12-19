import zipfile, glob, os
import sys
src = sys.argv[1] if len(sys.argv) > 1 else "."   # the ExamplePlugin clone the plugin was built in
out = "PaleSovereignFix.zip"   # named after the repository: the Plugin Manager looks for this name
files = [(os.path.join(src, r"x64\Release\Plugins\SovereignFix\SovereignFix.dll"), "Plugins/SovereignFix/SovereignFix.dll")]
for p in sorted(glob.glob(os.path.join(src, r"Plugins\SovereignFix\lang\*.json"))):
    files.append((p, "Plugins/SovereignFix/lang/" + os.path.basename(p)))
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for d in ("Plugins/", "Plugins/SovereignFix/", "Plugins/SovereignFix/lang/"):
        z.writestr(zipfile.ZipInfo(d), "")
    for p, arc in files:
        z.write(p, arc)
with zipfile.ZipFile(out) as z:
    names = z.namelist()
    assert not any("\\" in n for n in names)
    print("\n".join(names))
    print("ok", z.testzip() is None)
