# PolluxOS Disks

`polluxdesk_disks` is the desktop's disk manager: disks in a sidebar, the
selected disk's capacity map and partition table in the content pane, and
mount / unmount for the selected partition. It is deliberately closer to macOS
Disk Utility than to `gpart(8)`: read-mostly, with only two write operations.

## What it shows

- **Every disk in `kern.disks`**, with model, capacity, sector size, SSD/HDD
  hint, partition scheme and partition count.
- **The full partition map to scale** (a `dui` control that paints itself),
  including the free space between partitions. A mounted volume is drawn in
  the accent colour; an unmounted one in grey; free space in a lighter grey.
- **Per-partition type, size, state and usage**, read from the kernel rather
  than from `df` output: `getfsstat()` for the mounted ones, `fstyp` for the
  unmounted ones.
- **The mounted volumes across all disks** in a second sidebar section, so a
  volume is one click away even when a different disk is selected.

## What it can change

Only the mount state of a partition:

- **装载 (mount)** creates `/media/<label-or-device>` (via `mkdir -p`) and runs
  `mount -t <fstyp> /dev/<provider> <dir>`. NTFS is mounted read-only because
  FreeBSD's ntfs driver is read-only; the row then says `（只读）`. FAT and
  exFAT are mounted with the desktop user's uid/gid, so a stick is writable
  without root.
- **卸载 (unmount)** runs `umount <dir>`. The system volumes (`/`, `/usr`,
  `/var`, `/tmp`, `/home`) are refused outright, and a busy volume reports the
  error from `umount` instead of forcing it.

There is **no erase, format or partition editing**. Those need a confirmation
flow and a privileged helper service of their own; a disk tool that can destroy
a volume from a stray click is worse than one that cannot.

## Privileges

`mount(8)` and `umount(8)` need root. The app never prompts for a password --
it has no terminal to prompt on -- so it runs the command through:

1. `sudo -n`, then
2. `doas -n`

and reports the failure if neither is configured passwordlessly. On a
development machine that means the user needs something like

```
shxu ALL=(ALL) NOPASSWD: /sbin/mount, /sbin/umount, /bin/mkdir, /bin/rmdir
```

in `sudoers`, or a `permit nopass :wheel` line in `/usr/local/etc/doas.conf`.
Without it the window still works as a viewer, and the status bar says why the
action failed.

Reading the partition table and probing filesystems also needs read access to
`/dev` (the `operator` group; the FreeBSD installer puts the first user there).

## Build and run

The app is one of the `userland/polluxdesk` CMake components:

```sh
make userland                      # builds build/polluxdesk/bin/polluxdesk_disks
build/polluxdesk/bin/polluxdesk_disks          # select the first disk
build/polluxdesk/bin/polluxdesk_disks da0      # select da0 first
```

It is registered in the File menu as **磁盘管理器**, in the Launchpad, and the
dock gets a running-app tile automatically.

## Files

| File | Role |
| :--- | :--- |
| `DisksData.h/.cpp` | inventory (`kern.disks`, `geom disk list`, `gpart list`, `getfsstat`, `fstyp`), mount/unmount, text formatting. No dui types: builds and runs standalone. |
| `DiskWidgets.h/.cpp` | `PartitionMap` (capacity bar) and `UsageBar`, the two controls that paint themselves. |
| `DisksForm.h/.cpp` | the window: sidebar, disk card, table, actions, appearance timer. |
| `main.cpp` | `DUI_APP_ENTRY_ARGS` wrapper. |
