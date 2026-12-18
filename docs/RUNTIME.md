# AtlasDB native runtime

This package contains `bin/atlasdb` (or `bin/atlasdb.exe` on Windows) and
the client and demo scripts in `share/atlasdb/tools`. Run commands from
the package root, with compatible compiler/system libraries on PATH.
Python 3 is needed for the utilities but not for the executable.

Windows PowerShell:

```powershell
.\bin\atlasdb.exe --version
python .\share\atlasdb\tools\demo.py --exe .\bin\atlasdb.exe --work-dir .
```

Linux:

```sh
./bin/atlasdb --version
python3 share/atlasdb/tools/demo.py --exe bin/atlasdb --work-dir .
```

The demo creates fresh temporary data, performs local TCP CRUD and TTL,
restarts the process and verifies a checkpoint, then cleans up.
No public endpoint is supported. Back up closed data before upgrades.
The native package is not portable to arbitrary operating systems or
guaranteed to contain the required compiler runtime DLLs.

Documentation (relative to this file):

- [Deployment and backups](docs/DEPLOYMENT.md)
- [Protocol](docs/PROTOCOL.md)
- [WAL](docs/STORAGE_FORMAT.md)
- [Offline checkpoints](docs/SSTABLE_FORMAT.md)
- [Architecture](docs/ARCHITECTURE.md)
- [Reliability review](docs/RELIABILITY_REVIEW.md)
- [Benchmark methodology](docs/BENCHMARKS.md)
- [Test evidence](docs/TEST_REPORT.md)

Source-build recipes, raw benchmark data and full source files are in
the source repository, not this runtime ZIP. The package includes the MIT license notice for AtlasDB at its root. The package does not imply
a production certification or a public release.
