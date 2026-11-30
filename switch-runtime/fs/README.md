# Switch Starlet filesystem adaptation

`prepare.py` generates private copies of Starlet `card/card.cpp`,
`card/format.cpp` and `disc/image.cpp`, preserving the original checkout.
Source/adapted hashes are recorded in `private/switch-runtime/fs/sources.json`.
The WIA/RVZ parser, decompressor and card formats are unchanged.

## Integration

Run `python switch-runtime/fs/prepare.py` after upstream is available. In CMake:

- Replace `starlet_card` sources `card.cpp`, `format.cpp` with
  `${FB_PRIVATE}/fs/card_switch.cpp` and `${FB_PRIVATE}/fs/format_switch.cpp`.
- Replace `starlet_disc` source `image.cpp` with
  `${FB_PRIVATE}/fs/image_switch.cpp`.
- Exclude `starlet_disc`'s `install.cpp` from the console product: the desktop
  installer is not needed to read a disc and has additional POSIX tree-removal
  dependencies. Do not replace its operations with successful stubs.
- Add `switch-runtime/fs/fs_compat.cpp` to one linked library (for example
  `starlet_disc`), and include `switch-runtime/fs` in both libraries.
- Compile both libraries and the helper with `_GNU_SOURCE`. This exposes the
  SDK's implemented `strnlen`; it alone does not supply missing `pread`.
- The runtime `exi.cpp` also accesses `local.tm_gmtoff`. Replace it with
  `fb_switch_utc_offset(now)` and include `fs_compat.h` in that adapter.

## Actual behavior and limits

- `fb_switch_pread` uses real `lseek`, `read` and position restoration under a
  mutex. It preserves errors, EOF and short reads; no fabricated data is returned.
  All adapted image/card positioned reads use it. Concurrent ordinary seek/read
  users on the same descriptor would need the same lock; these sources keep their
  descriptors private and use only the positioned wrapper.
- `off_t` must be at least 64 bits, checked by static assertion.
- `O_CLOEXEC` is removed because an NRO does not spawn/exec child processes.
- File writes retain the original checked write loop, `fsync`, close and rename.
  The Linux directory-fsync tail is replaced with a real `fsdevTranslatePath` and
  `fsFsCommit` on Switch. Failed commit returns `EIO` and logs the actual Result;
  it does not acknowledge durable save success. A commit may fail after rename,
  meaning the destination changed but durability is unconfirmed.
- Since 0.8.5, an existing-file rename returning EEXIST uses a retained
  `.fb-previous` file, committed before installing the new payload. Recovery runs
  before card loading; never delete the previous payload before confirming the
  new target. `file_replace.cpp` is shared with GCI import and Extra settings.
  This is a recoverable sequence, not a claim of one atomic rename on this FS.
- Card timestamp timezone offset uses `timeInitialize`,
  `timeToCalendarTimeWithMyRule` / `TimeCalendarAdditionalInfo.offset`, and
  `timeExit`. Service/conversion failure throws; it does not guess UTC.
- Installed SDK has `strnlen`, `fsync` and the above libnx filesystem/time APIs.
  No `pread` symbol was found in libc, libsysbase or libnx, despite a conditional
  declaration in `sys/unistd.h`.
- The user confirmed GCI import/reopen/load in 0.8.3 on V1/OLED. The saves option
  is enabled. A new-progress save/close/load remains untested physically, as do
  the recovery changes in 0.8.5. Host checks do not replace those observations.

## Tests

Host `test_io.cpp`: 800 concurrent positioned reads with expected bytes,
descriptor-position preservation, EOF and invalid descriptor/negative-offset
errors. Adapted `card`, `format`, `image` and helper compile to Switch ARM64
with devkitA64 GCC 16.1.0.

Additional `test_disc.cpp` passed on the original RVZ via the adapted reader:
game ID, exact equality of its main DOL to the extracted input, concurrent
boot-header reads and rejection of out-of-disc reads.

The original Starlet `card_tests.cpp` suite also passed linked against the adapted
card/format sources and the host implementation of the helper. Its deliberately
damaged GCI/identity and unavailable-directory fixtures generated expected errors.
This checks real host filesystem operations; it does not prove SD-card commit
semantics on a Switch.
