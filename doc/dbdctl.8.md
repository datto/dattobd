## NAME

dattobd - Control the Datto block device kernel module.

## SYNOPSIS

`dbdctl <sub-command> [<args>]`

## DESCRIPTION

`dbdctl` is the userspace tool used to manage the dattobd kernel module. It provides an interface to create, delete, reload, transition, and configure on-disk snapshots and certain parameters of the kernel module itself.

This manual page describes `dbdctl` briefly. More detail is available in the Git repository located at https://github.com/datto/dattobd. 

## OPTIONS
    -c cache-size
         Specify how big the in-memory data cache can grow to (in MB). Defaults to 300 MB.

    -f fallocate
         Specify the maximum size of the COW file on disk.

    -d cow-device
         Optional. Specify the block device that holds the COW file. Defaults to the block
         device being snapshot. See "COW FILE ON ANOTHER BLOCK DEVICE" below.

## SUB-COMMANDS

### setup-snapshot

`dbdctl setup-snapshot [-c <cache size>] [-f <fallocate>] [-d <cow device>] <block device> <cow file path> <minor>`

Sets up a snapshot of `<block device>`, saving all COW data to `<cow file path>`. The snapshot device will be `/dev/datto<minor>`. The minor number will be used as a reference number for all other `dbdctl` commands. `<cow file path>` must be a path on the `<block device>`, or on `<cow device>` if `-d` is given.

### reload-snapshot

`dbdctl reload-snapshot [-c <cache size>] [-d <cow device>] <block device> <cow file> <minor>`

Reloads a snapshot. This command is meant to be run before the block device is mounted, after a reboot or after the driver is unloaded. It notifies the kernel driver to expect the block device specified to come back online. This command requires that the snapshot was cleanly unmounted in snapshot mode beforehand. If this is not the case, the snapshot will be put into the failure state once it attempts to come online. The minor number will be used as a reference number for all other `dbdctl` commands. If the COW file is on another block device, give that device with `-d` and `<cow file>` as an absolute path.

### reload-incremental

`dbdctl reload-incremental [-c <cache size>] [-d <cow device>] <block device> <cow file> <minor>`

Reloads a block device that was in incremental mode. See `reload-snapshot` for restrictions.

### transition-to-incremental

`dbdctl transition-to-incremental <minor>`

Transitions a snapshot COW file to incremental mode, which only tracks which blocks have changed since a snapshot started. This will remove the associated snapshot device.

### transition-to-snapshot

`dbdctl transition-to-snapshot [-f <fallocate>] [-d <cow device>] <cow file> <minor>`

Transitions a block device in incremental mode to snapshot mode. This call ensures no writes are missed between tearing down the incremental and setting up the new snapshot. The new snapshot data will be recorded in `<cow file>`. The old cow file will still exist after this and can be used to efficiently copy only changed blocks using a tool succh as `update-img`. Without `-d` the new COW file is on the block device being snapshot, also when the incremental kept its COW file on another device; with `-d` it is on `<cow device>`.

### destroy

`dbdctl destroy <minor>`

Cleanly and completely removes the snapshot or incremental, unlinking the associated COW file.

### reconfigure

`dbdctl reconfigure [-c <cache size>] <minor>`

Allows you to reconfigure various parameters of a snapshot while it is online. Currently only the index cache size (given in MB) can be changed dynamically.

### expand-cow-file

`dbdctl expand-cow-file <size> <minor>`

Expands cow file in snapshot mode by size (given in megabytes).

### reconfigure-auto-expand

`dbdctl reconfigure-auto-expand [-n <steps limit>] <step size> <minor>`

Enable auto-expand of cow file in snapshot mode by <step size> (given in megabytes). Auto-expand works in that way that at least <reserved space> (given in megabytes) is left available after each step for regular users of filesystem.

### COW FILE ON ANOTHER BLOCK DEVICE

By default the COW file is on the block device being snapshot, and nothing changes for commands that do not use `-d`. With `-d <cow device>`, `setup-snapshot`, `reload-snapshot`, `reload-incremental` and `transition-to-snapshot` keep the COW file on another block device instead, for example when the device being snapshot is nearly full. The rules:

* `<cow device>` must be mounted read-write for `setup-snapshot` and `transition-to-snapshot`, and the COW file must be on it. Give the COW file as an absolute path; for the reload commands this is required.
* `<cow device>` must not be the block device being snapshot (or a partition of it, or the disk it is a partition of), and must not itself be snapshot by any minor. Several minors may keep their COW files on the same `<cow device>`.
* The snapshot or incremental is active only while both devices are mounted read-write. Unmounting or remounting read-only the device being snapshot makes it dormant, as usual; it becomes active again when both are mounted read-write again, in either order.
* While it is active, the COW device cannot be unmounted or remounted read-only: the COW file stays open and the kernel returns EBUSY. The device being snapshot is still mounted read-write, and its writes would go untracked without the COW device. Unmount the device being snapshot first.
* After a reload, mount the COW device before mounting the device being snapshot read-write. If the device being snapshot is mounted read-write first, writes to it could not be tracked, and the reloaded minor is put into the failure state. Mounting it read-only first is fine.
* `/proc/datto-info` shows `cow_device` and `cow_file_absolute` for such minors.

### EXAMPLES

`# dbdctl setup-snapshot /dev/sda1 /var/backup/datto 4`

This command will set up a new COW snapshot device tracking `/dev/sda1` at `/dev/datto4`. This block device is backed by a new file created at the path `/var/backup/datto`.

`# dbdctl transition-to-incremental 4`

Transitions the snapshot specified by the minor number to incremental mode.

`# dbdctl transition-to-snapshot /var/backup/datto1 4`

Cleanly transitions the incremental to a new snapshot, using `/var/backup/datto1` as the new COW file. At this point a second backup can be taken, either doing a full copy with a tool like `dd` or an incremental copy using a tool such as `update-img`, if a previous snapshot backup exists.

`# dbdctl reconfigure -c 400 4`

Reconfigures the block device to have an in-memory index cache size of 400 MB.

`# dbdctl destroy 4`

This will stop tracking `/dev/sda1`, remove the associated `/dev/datto4` (since the device is in snapshot mode), delete the COW file backing it, and perform all other cleanup.

`# dbdctl reload-snapshot /dev/sda1 /var/backup/datto1 4`

After a reboot, this command may be performed in the early stages of boot, before the block device is mounted read-write. This will notify the driver to expect a block device `/dev/sda1` that was left in snapshot mode to come online with a COW file located at `/var/backup/datto1` (relative to the mountpoint), and that the reloaded snapshot should come online at minor number 4. If a problem is discovered when the block device comes online, this block device will be put into the failure state, which will be reported in `/proc/datto-info`

`# dbdctl reload-incremental /dev/sda5 /var/backup/datto1 4`

This will act the same as `reload-snapshot`, but for a device that was left in incremental mode.

`# dbdctl setup-snapshot -d /dev/sdb1 /dev/sda1 /mnt/backup/datto 4`

Sets up a snapshot of `/dev/sda1` with its COW file on `/dev/sdb1`, which is mounted at `/mnt/backup`.

`# dbdctl reload-incremental -d /dev/sdb1 /dev/sda1 /mnt/backup/datto 4`

After a reboot, reloads that minor as an incremental. `/dev/sdb1` must be mounted at `/mnt/backup` again before `/dev/sda1` is mounted read-write.

## Bugs

## Author

    Tom Caputi (tcaputi@datto.com)
