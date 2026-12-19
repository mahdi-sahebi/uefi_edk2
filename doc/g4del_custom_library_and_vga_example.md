# Adding a custom EDK2 library, with a G4DEL VGA example

![Visual table of contents for Adding a custom EDK2 library, with a G4DEL VGA example](../images/cards/g4del_custom_library_and_vga_example.png)

*Visual summary card generated from this Markdown page; it is a navigation aid, not a board capture.*

This guide explains how this repository adds and links a custom UEFI
library, using the G4DEL early VGA breadcrumb helpers as a worked example.
It belongs to the EDK2 repository; the companion coreboot build, serial/SOL,
and HOB guide belongs to the coreboot repository at
`/home/uefi/workspace/uefi_coreboot/doc/build.md`.

A successful EDK2 build proves only that the library compiled and was
resolved into the selected modules. It does not prove that the board displays
text, reaches DXE, or accepts boot-menu input.

[Porting and debugging guide](g4del_porting_and_debugging.md) · [DXE investigation](g4del_dxe_investigation.md) · [Branch map](g4del_branch_map.md)

## 1. What an EDK2 library is

An EDK2 library is reusable C code built into one or more modules. There are
two common integration patterns:

1. **A new implementation of an existing library class.** For example,
   `SerialPortLib` and `PlatformHookLib` each have a fixed class interface and
   several implementations. The platform selects one implementation in the
   DSC (`[LibraryClasses]`), and a module that already lists the class in its
   INF gets that implementation. No new DEC declaration is required when the
   class already exists.
2. **A new library class with a new API.** The package DEC declares the class
   and its public header, the library INF provides an implementation, the
   platform DSC maps the class to that implementation, and each consumer INF
   lists the class and includes the header. `G4delDiagnosticChecksLib` in
   `DasharoPayloadPkg` is an example of this pattern.

The key files have different jobs:

| File | Responsibility |
| --- | --- |
| `DasharoPayloadPkg/Include/Library/<Name>.h` | Public API header exposed by the library class. |
| `DasharoPayloadPkg/Library/<Name>/<Name>.inf` | Library module metadata, sources, package dependencies, and class dependencies. |
| `DasharoPayloadPkg/DasharoPayloadPkg.dec` | Package include roots and declarations of new library classes/headers. |
| `DasharoPayloadPkg/DasharoPayloadPkg.dsc` | Platform mapping from each library class to one INF implementation. |
| Consumer module `.inf` | Lists the library class the module consumes. |
| Consumer module `.c` | Includes the public header and calls the API. |

Libraries are not added directly to the FDF as boot entries. The module
that consumes the library is what gets dispatched or executed.

## 2. Existing examples in this tree

### A new API class: `G4delDiagnosticChecksLib`

The package already declares the include root and the class:

```ini
# DasharoPayloadPkg/DasharoPayloadPkg.dec
[Includes]
  Include

[LibraryClasses]
  G4delDiagnosticChecksLib|Include/Library/G4delDiagnosticChecks.h
```

The header lives at `DasharoPayloadPkg/Include/Library/G4delDiagnosticChecks.h`
(`#include <Library/G4delDiagnosticChecks.h>` from consumers). Its
implementation INF declares the class and its own dependencies:

```ini
# DasharoPayloadPkg/Library/G4delDiagnosticChecks/G4delDiagnosticChecks.inf
[Defines]
  INF_VERSION                    = 0x00010005
  BASE_NAME                      = G4delDiagnosticChecks
  FILE_GUID                      = 86D97B3F-2962-48BA-BE6E-66995FB7F73A
  MODULE_TYPE                    = BASE
  VERSION_STRING                 = 1.0
  LIBRARY_CLASS                  = G4delDiagnosticChecksLib

[Sources]
  G4delDiagnosticChecks.c

[Packages]
  MdePkg/MdePkg.dec
  DasharoPayloadPkg/DasharoPayloadPkg.dec

[LibraryClasses]
  BaseLib
```

The platform DSC maps the class to that INF:

```ini
# DasharoPayloadPkg/DasharoPayloadPkg.dsc, [LibraryClasses]
G4delDiagnosticChecksLib|DasharoPayloadPkg/Library/G4delDiagnosticChecks/G4delDiagnosticChecks.inf
```

A consumer adds the class to its own `[LibraryClasses]` and includes the
header. `MdeModulePkg/Core/Dxe/DxeMain.inf` does exactly that for
`G4delDiagnosticChecksLib`, and `DxeMain.c` includes
`<Library/G4delDiagnosticChecks.h>`.

### An existing class with a platform-specific implementation

`SerialPortLib`, `PlatformHookLib`, and `DebugLib` already exist as library
classes in other packages. The G4DEL platform supplies specific instances:

- `DasharoPayloadPkg/Library/SecSerialPortLib/SecSerialPortLib.inf` implements
  `SerialPortLib` for SEC/DXE early serial output.
- `DasharoPayloadPkg/Library/PlatformHookLib/PlatformHookLib.inf` implements
  `PlatformHookLib` and has a constructor that parses coreboot's serial
  record into PCDs.
- `DasharoPayloadPkg/DasharoPayloadPkg.dsc` maps the classes globally or in a
  scoped section such as `[LibraryClasses.common.DXE_CORE]` or
  `[LibraryClasses.IA32.SEC]`.

Use this pattern for a new VGA implementation only if it can satisfy an
existing standard class. For G4DEL's row-based breadcrumb helper, the API is
not a standard UEFI library contract, so a new class is clearer.

## 3. Worked example: moving the VGA breadcrumb helpers

`DasharoPayloadPkg/BlSupportPei/BlSupportPei.c` currently defines these
exports:

```c
void mde_3_edkii_vga_write_at_offset(unsigned int line, unsigned int offset,
                                     const char *string);
void mde_3_edkii_vga_print(unsigned int line, const char *string);
void mde_3_edkii_vga_sprintf(unsigned int line, const char *format, ...);
void mde_3_edkii_vga_clear(void);
```

They write 16-bit character/attribute cells to `0xB8000` unless
`GOOXI_G4DEL_LINEAR_GRAPHICS` is defined, in which case they compile to
no-ops. Other early files, including SEC and DXE IPL, have their own VGA
helpers. That duplication makes a small shared library useful.

The example below is a target design for a new class named
`G4delVgaBreadcrumbLib`; it is not claiming that the refactor is already
present in the source.

### Step 1: add the public header

Create `DasharoPayloadPkg/Include/Library/G4delVgaBreadcrumbLib.h`:

```c
#ifndef G4DEL_VGA_BREADCRUMB_LIB_H_
#define G4DEL_VGA_BREADCRUMB_LIB_H_

#include <Uefi/UefiBaseType.h>

VOID
G4delVgaWriteAtOffset (
  IN UINTN       Row,
  IN UINTN       Column,
  IN CONST CHAR8 *Text
  );

VOID
G4delVgaPrint (
  IN UINTN       Row,
  IN CONST CHAR8 *Text
  );

VOID
G4delVgaClear (
  VOID
  );

#endif
```

If the library must support `Print`-style formatting, add a separate
`G4delVgaPrintFormat` API that uses `AsciiVSPrint`, add `PrintLib` to both
the implementation INF's `[LibraryClasses]` and the consuming module's
`[LibraryClasses]`; do not place a variadic implementation in a header.

### Step 2: add the library implementation and INF

Create `DasharoPayloadPkg/Library/G4delVgaBreadcrumbLib/` with a `.c` file
containing the implementation and an INF such as:

```ini
## @file
# G4DEL early VGA text breadcrumb helpers.
##

[Defines]
  INF_VERSION                    = 0x00010005
  BASE_NAME                      = G4delVgaBreadcrumbLib
  # Generate a new UUID (for example with uuidgen) for this module.
  FILE_GUID                      = REPLACE-WITH-NEW-UUID
  MODULE_TYPE                    = BASE
  VERSION_STRING                 = 1.0
  LIBRARY_CLASS                  = G4delVgaBreadcrumbLib

[Sources]
  G4delVgaBreadcrumbLib.c

[Packages]
  MdePkg/MdePkg.dec
  DasharoPayloadPkg/DasharoPayloadPkg.dec

[LibraryClasses]
  BaseLib
```

`MODULE_TYPE = BASE` means the code is usable in PEI, DXE, and application
modules that support base libraries. `FILE_GUID` must be a new unique GUID;
do not copy the GUID of another library module. `[LibraryClasses]` inside a
library INF lists the classes that the library itself calls, not the class
it exports.

The implementation should keep the linear-graphics guard from
`BlSupportPei.c`: in linear mode, writing `0xB8000` can corrupt an active
graphics setup, so the helper must not write to the legacy aperture. A
useful diagnostic can mirror the message through `DebugLib`/SOL while the
legacy text write stays disabled.

### Step 3: declare the new class in the package DEC

Add one line under `[LibraryClasses]` in
`DasharoPayloadPkg/DasharoPayloadPkg.dec`:

```ini
[LibraryClasses]
  G4delVgaBreadcrumbLib|Include/Library/G4delVgaBreadcrumbLib.h
  G4delDiagnosticChecksLib|Include/Library/G4delDiagnosticChecks.h
```

`[Includes] Include` is already present at the top of the DEC, so the header
is reachable as `<Library/G4delVgaBreadcrumbLib.h>`. The right-hand side of
a `[LibraryClasses]` declaration is the header path relative to the package
root, not the library `.inf` path.

### Step 4: map the class to an implementation in the platform DSC

Add the mapping to the platform `[LibraryClasses]` section in
`DasharoPayloadPkg/DasharoPayloadPkg.dsc`, near the existing G4DEL library:

```ini
  G4delDiagnosticChecksLib|DasharoPayloadPkg/Library/G4delDiagnosticChecks/G4delDiagnosticChecks.inf
  G4delVgaBreadcrumbLib|DasharoPayloadPkg/Library/G4delVgaBreadcrumbLib/G4delVgaBreadcrumbLib.inf
```

A global mapping applies to every module type that consumes the class. Use a
scoped mapping when only one stage should get a different implementation:

```ini
[LibraryClasses.common.PEIM]
  G4delVgaBreadcrumbLib|DasharoPayloadPkg/Library/G4delVgaBreadcrumbLib/G4delVgaBreadcrumbLib.inf
```

A `[Components]` entry can also override a library for a single module:

```ini
  DasharoPayloadPkg/BlSupportPei/BlSupportPei.inf {
    <LibraryClasses>
      G4delVgaBreadcrumbLib|DasharoPayloadPkg/Library/G4delVgaBreadcrumbLib/G4delVgaBreadcrumbLib.inf
  }
```

Prefer the narrowest mapping that expresses the intended platform behavior;
a global mapping is simplest for a shared diagnostic helper.

### Step 5: consume the class in the module INF and source

In `DasharoPayloadPkg/BlSupportPei/BlSupportPei.inf`, add the class to the
module's `[LibraryClasses]`:

```ini
[LibraryClasses]
  PeimEntryPoint
  PeiServicesLib
  BaseLib
  BaseMemoryLib
  DebugLib
  HobLib
  PcdLib
  BlParseLib
  MtrrLib
  IoLib
  PlatformSupportLib
  G4delVgaBreadcrumbLib
```

Then replace the local helper declarations/prototypes in the source with
the public include and call the class API:

```c
#include <Library/G4delVgaBreadcrumbLib.h>

G4delVgaClear ();
G4delVgaPrint (0, "BlSupportPei entry");
```

Keep the library calls in the module that needs them; do not include a
library `.c` file directly or copy its implementation back into the module.
If the implementation needs another library (for example `PrintLib`), list
that dependency in the library's INF, not only in the consumer's INF.

### Step 6: build and verify resolution

The supported build path for this checkout is the coreboot payload wrapper:

```sh
# from the coreboot repository root
make defconfig KBUILD_DEFCONFIG=configs/config.gooxi_g4del
make clean
make -j"$(nproc)"
```

The wrapper invokes the platform DSC
(`DasharoPayloadPkg/DasharoPayloadPkg.dsc`) with the board's serial,
SMMSTORE, graphics, and debug settings and produces `build/UEFIPAYLOAD.fd`.
The build log should show the new library INF being compiled and linked
into every consumer that lists the class. Check the generated build output
for the module and the final payload before flashing. A missing class
mapping, a missing `[Packages]` DEC entry, or a stale package path usually
fails at build/parse time rather than at runtime; do not work around it by
copying libraries into the consuming module.

## 4. Integration checklist

- [ ] Public header is under `DasharoPayloadPkg/Include/Library/` and uses a
  unique include guard.
- [ ] Library INF has a newly generated unique `FILE_GUID` (not the example
  placeholder), `MODULE_TYPE = BASE` (or the correct stage type), and the
  intended `LIBRARY_CLASS` name.
- [ ] New class is declared in `DasharoPayloadPkg.dec` with the header path.
- [ ] Platform DSC maps the class to the library INF.
- [ ] Every consumer INF lists the class in `[LibraryClasses]`.
- [ ] The library INF lists only the packages/classes it actually uses.
- [ ] The implementation does not assume `0xB8000` is safe when linear
  graphics is selected.
- [ ] Build output shows the library resolved; a payload hash or build log
  is recorded with the source revision.
- [ ] A board test, not the build, establishes visible output or interactive
  input.

## 5. G4DEL-specific cautions

- `CONFIG_GENERIC_LINEAR_FRAMEBUFFER=y` in coreboot selects a linear display
  path for this build. Legacy `0xB8000` writes are useful only when the
  legacy text mode is intentionally active; in linear mode, diagnostics
  must not corrupt the framebuffer. Use SOL/DebugLib for the authoritative
  early trace.
- The coreboot EDK2 wrapper passes `-D GOOXI_G4DEL_LINEAR_GRAPHICS=TRUE` for
  G4DEL when `CONFIG_GENERIC_LINEAR_FRAMEBUFFER=y`. A new VGA helper must
  honor the same condition or choose a runtime check; do not silently write
  to VGA memory.
- `BlSupportPei` creates graphics and SMMSTORE HOBs after validating their
  inputs. A library used by those paths should return an error/status when a
  range or HOB is invalid, not hide a failure behind a decorative print.
- The serial backend for this board uses AST SOL at `0x2f8` through the
  payload build flags. VGA and SOL are separate observation channels; a VGA
  breadcrumb does not prove that the BMC SOL path is working, and a SOL
  message does not prove that a monitor displayed anything.
- Source/build success is not a hardware result. Keep the [coreboot build
  guide](../../../../../../doc/build.md) and the [current G4DEL
  guide](../../../../../../doc/g4del_boot_menu/README.md) distinct from
  this library design note when recording future captures.

[Porting and debugging guide](g4del_porting_and_debugging.md) · [DXE investigation](g4del_dxe_investigation.md) · [Branch map](g4del_branch_map.md)
