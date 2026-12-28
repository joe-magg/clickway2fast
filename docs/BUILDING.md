# Building clickway2fast

## Requirements

- Linux x86-64, KDE Plasma 6 on Wayland with `xdg-desktop-portal-kde`
- Blood `0.0.26` (pinned in `package.blood`)
- Clang 19+
- wgpu-native v29, Wayland, XCB, xkbcommon, FreeType, HarfBuzz, Fontconfig, `systemd-devel`
- `rpmbuild` for packaging

## Development build

```sh
export BLOOD_CC=/path/to/wgpu-clang   # Clang wrapper with UI deps + wgpu-native
blood test
blood check
blood lint
blood build -o clickway2fast
./scripts/install-dev-desktop.sh      # registers the dev desktop ID for KDE's portal
./clickway2fast
```

`install-dev-desktop.sh` installs a desktop file matching `io.github.joe-magg.clickway2fast` under
`~/.local/share/applications/` so KDE's portal accepts the checkout; the RPM installs the system
copy. `native/wgpu-clang-pkg` is the package-build wrapper (`RUNPATH` pointing at
`/usr/lib64/clickway2fast`).

To run the helper separately during development:

```sh
CW2F_SOCKET=/tmp/cw2f-test.sock ./clickway2fast --daemon &
CW2F_SOCKET=/tmp/cw2f-test.sock ./clickway2fast
```

## RPM build

```sh
./scripts/build-rpm.sh
```

Builds the binary and runs `rpmbuild -bb packaging/clickway2fast.spec`; the spec currently packages
the prebuilt x86-64 binary. The resulting RPM is written to
`target/rpm/RPMS/x86_64/clickway2fast-*.rpm`.

The build script finds Blood via `BLOOD` (or `blood` on `PATH` / `~/.blood/bin/blood`). It uses the
UI prefix from `WGPU_PREFIX` (default `~/.local/blood-ui`); `BLOOD_CLANG`,
`BLOOD_CLANG_RESOURCE_DIR`, and `BLOOD_CLANG_LIBDIR` configure the local Clang/wgpu toolchain.
