# Build the release zip: release/OGSR-GA-Coop-<version>.zip (run from the repo root after build_engine.cmd).
# Contents (keep it this simple): bin_x64_coop/xrEngine.exe, the git-tracked gamedata files, "Play Co-op.bat",
# README-COOP.txt. Refuses if any shipped file contains this PC's Windows user name.
import getpass, os, re, subprocess, sys, zipfile

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(root)

readme = os.path.join("release_src", "README-COOP.txt")
m = re.search(rb"CO-OP (\d+(?:\.\d+)+)", open(readme, "rb").read())
if not m:
    sys.exit("no version in README-COOP.txt")
version = m.group(1).decode()

files = [("Play Co-op.bat", os.path.join("release_src", "Play Co-op.bat")),
         ("README-COOP.txt", readme),
         ("bin_x64_coop/xrEngine.exe", os.path.join("engine", "bin_x64", "xrEngine.exe")),
         ("bin_x64_coop/steam_api64.dll", os.path.join("engine", "redist", "steam_api64.dll"))]  # Steam join
tracked = subprocess.run(["git", "ls-files", "gamedata"], capture_output=True, text=True, check=True).stdout.split()
files += [(t, t) for t in tracked]

user = getpass.getuser().lower().encode()
bad = []
for arc, src in files:
    data = open(src, "rb").read().lower()
    if user in data or user.decode().encode("utf-16-le") in data:
        bad.append(arc)
if bad:
    sys.exit("Windows user name found in: %s" % bad)

os.makedirs("release", exist_ok=True)
out = os.path.join("release", "OGSR-GA-Coop-%s.zip" % version)
tmp = out + ".new"
with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as z:
    for arc, src in files:
        z.write(src, arc)
os.replace(tmp, out)
print("zip:", out, len(files), "files,", os.path.getsize(out), "bytes")
