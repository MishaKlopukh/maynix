# MAYNIX 1.0

For boot profiles, startup services, `svc` commands, clean shutdown, and
emulator graphics configuration, see [Init and services](docs/INIT.md).

This is the README for the MAYNIX operating system. The changes made to the build system are:

## Key Changes Made

1. **Removed hardcoded file creation**: All hardcoded file generation in the Makefile has been removed and replaced with a dynamic approach that uses existing files from the `rootfs` directory.

2. **New build targets for rootfs bundling**:
   - `build/rootfs_mayn64`: Creates a bundled directory structure for 64-bit builds
   - `build/rootfs_mayn32`: Creates a bundled directory structure for 32-bit builds

3. **Updated mkdisk.c behavior**:
   - The mkdisk tool now only uses the rootfs content that is provided via the `-rootfs` parameter
   - No hardcoded files are created anymore
   - All binaries and source files are properly copied to the build directory structure

4. **Build process improvements**:
   - The main disk image targets (`maynix64.img`, `maynix32.img`) now use the new bundled rootfs directories
   - This approach makes the build system more maintainable and consistent

## Build Process

To build the system, run:

```bash
make all
```

This will create:
- 64-bit and 32-bit bootable disk images
- Stage1 and stage2 bootloaders
- All kernel modules and userland applications
- The bundled rootfs structures in `build/rootfs_mayn{arch}` directories

## Rootfs Structure

The `rootfs` directory now serves as the single source of truth for all files that will be included in the disk images. Files are copied from this directory to the build output during the build process.
