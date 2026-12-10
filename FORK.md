# op1-stereo

Maintainer notes for this fork. What it does and how to use it: `README.md`. Hundekraft's own readme: `HUNDEKRAFT.md`.

## Branches and tags

| Ref | What it holds |
|---|---|
| `hundekraft` | Hundekraft source releases, unchanged, one commit per release |
| `hundekraft-<version>` tags | The commit of each imported release, for example `hundekraft-3.3.2` |
| `main` | Our work: the hundekraft source plus our changes |

`git diff hundekraft..main` shows every change we made to hundekraft.

Hundekraft publishes its source only as release tarballs (with SHA-256 files) in the `source/` folder of
https://github.com/Hundekraft/op1-workshop. There is no upstream Git history to fork.

## Update to a new hundekraft release

```sh
scripts/import-hundekraft.sh 3.4     # downloads, checks the SHA-256 and the archive, commits to `hundekraft`, tags
git merge hundekraft-3.4             # on main; resolve conflicts in our changes
```

Upstream's `README.md` lives here as `HUNDEKRAFT.md`. An import that changes it shows as a conflict on
`README.md`: take upstream's text into `HUNDEKRAFT.md` and keep ours in `README.md`.

## Build

The firmware build is hundekraft's own: read `HUNDEKRAFT.md` and `PLUGIN_GUIDE.md`. `build.py` needs your own
unmodified R246 (`op1_246.op1`) and a Blackfin toolchain (GCC 13.3.0 and binutils); the op1-patterns (arranger)
repository builds that toolchain with `make toolchain`.

Build with `/usr/bin/python3 build.py ...` (macOS system Python). Its SQLite zeroes freed page space, so unmodified
3.3.2 builds to `d1ef4bdf1795cdc0...`. The published hash `e6592cd5...` differs only in `content/op1_factory.db`:
the SQLite version stamp in its header (bytes 96..99, the publisher's 3.51.0). Executable code and every plugin are
byte-identical. Homebrew or uv Python gives other hashes because their SQLite leaves stale bytes in freed pages.

## Rules

- Never commit R246, a built firmware, LDR or `.op1` files, extracted firmware data or toolchain binaries.
  `build/`, `firmware/` and `toolchain/` are ignored.
- Keep every existing core export and `OP1_PLUGIN_API` unchanged, so workshop plugins (and the arranger) keep loading.
- The arranger reads R246 words listed in op1-patterns `arranger/r246.h`; changes near those must be checked
  against it.

## License

GPL-3.0-or-later with the OP-1 firmware permission, as hundekraft (`LICENSE`, `NOTICE`, unchanged).
