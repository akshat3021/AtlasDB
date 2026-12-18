"""Install into an isolated prefix and execute only installed runtime files."""
from pathlib import Path
import subprocess
import sys
import tempfile

def main():
    cmake, build, config = sys.argv[1:]
    with tempfile.TemporaryDirectory(prefix="atlas-install-", dir=build) as root:
        prefix = Path(root) / "install with spaces"
        cmd = [cmake, "--install", build, "--prefix", str(prefix)]
        if config:
            cmd += ["--config", config]
        subprocess.run(cmd, timeout=60, check=True)
        exe = prefix / "bin" / ("atlasdb.exe" if sys.platform == "win32" else "atlasdb")
        scripts = prefix / "share" / "atlasdb" / "tools"
        docs = prefix / "share" / "atlasdb" / "docs"
        for file in [exe, prefix / "LICENSE", scripts / "atlas_client.py", scripts / "healthcheck.py",
                     scripts / "demo.py", prefix / "share" / "atlasdb" / "README.md", docs / "DEPLOYMENT.md", docs / "STORAGE_FORMAT.md"]:
            if not file.is_file():
                raise RuntimeError(f"Missing installed file: {file.name}")
        result = subprocess.run([str(exe), "--version"], capture_output=True, text=True,
                                timeout=15, check=True)
        if not result.stdout.startswith("AtlasDB "):
            raise RuntimeError("Installed version command failed")
        subprocess.run([sys.executable, str(scripts / "demo.py"), "--exe", str(exe),
                        "--work-dir", root], cwd=root, timeout=120, check=True)
        if list(Path(root).glob("atlas-demo-*")):
            raise RuntimeError("Demo left data behind")
if __name__ == "__main__":
    main()
