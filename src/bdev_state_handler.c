#include "bdev_state_handler.h"
#include <linux/version.h>
#include "snap_device.h"

/**
 * auto_transition_dormant() - Transitions an active snapshot to dormant.
 *
 * @minor: the device's minor number.
 * @snap_devices: the array of snap devices.
 */
static void auto_transition_dormant(unsigned int minor, snap_device_array snap_devices)
{
        LOG_DEBUG("ENTER %s minor: %d", __func__, minor);

        mutex_lock(&ioctl_mutex);
        __tracer_active_to_dormant(snap_devices[minor]);
        mutex_unlock(&ioctl_mutex);
        
        LOG_DEBUG("EXIT %s", __func__);
}

/**
 * auto_transition_active() - Transitions a device to an active state
 *                            whether snapshot or incremental.
 *
 * @minor: the device's minor number.
 * @dir_name: the user-space supplied directory name of the mount.
 * @snap_devices: the array of snap devices.
 */
static void auto_transition_active(unsigned int minor, const char *dir_name, snap_device_array_mut snap_devices)
{
        struct snap_device *dev = snap_devices[minor];

        LOG_DEBUG("ENTER %s minor: %d", __func__, minor);
        mutex_lock(&ioctl_mutex);

        if (test_bit(UNVERIFIED, &dev->sd_state)) {
                if (test_bit(SNAPSHOT, &dev->sd_state))
                        __tracer_unverified_snap_to_active(dev, dir_name, snap_devices);
                else
                        __tracer_unverified_inc_to_active(dev, dir_name, snap_devices);
        } else
                __tracer_dormant_to_active(dev, dir_name);

        mutex_unlock(&ioctl_mutex);

        LOG_DEBUG("EXIT %s", __func__);
}

/*
 * A snapshot device with its cow file on a separate cow device depends on two
 * mounts: the device being snapshot and the cow device. It only becomes
 * active when both are mounted read-write.
 */
#define COW_DEVS_ALL_MOUNTED 2

/**
 * __cow_devs_mounted() - Counts how many of the device being snapshot and the
 *                        cow device of a snapshot device are mounted
 *                        read-write.
 *
 * @base: The &struct block_device being snapshot.
 * @dev: The &struct snap_device, with a separate cow device.
 *
 * Return: 0, 1 or COW_DEVS_ALL_MOUNTED.
 */
static int __cow_devs_mounted(struct block_device *base,
                              const struct snap_device *dev)
{
        return dattobd_bdev_mounted_writable(base) +
               dattobd_bdev_mounted_writable(dev->sd_cow_dev->bdev);
}

/**
 * __cow_dev_umount_while_active() - Logs why an umount or read-only remount of
 *                                   the cow device of an active snapshot
 *                                   device fails.
 *
 * @dev: The &struct snap_device, active, with a separate cow device.
 * @minor: the device's minor number.
 *
 * The snapshot device stays active and keeps its cow file open, so the kernel
 * fails the umount or remount with EBUSY. Going dormant instead would let it
 * succeed, but the device being snapshot is still mounted read-write: its
 * writes would go untracked until the cow device is mounted again (held in
 * memory, and lost if the system goes down first).
 */
static void __cow_dev_umount_while_active(const struct snap_device *dev,
                                          unsigned int minor)
{
        LOG_WARN("cow device '%s' holds the cow file of active snapshot "
                 "device %u; unmount or remount read-only the snapshotted "
                 "device first", dev->sd_cow_dev_path, minor);
}

/**
 * __handle_cow_dev_mount_nowrite() - Handles the umount or read-only remount
 *                                    of a block device for snapshot devices
 *                                    with a separate cow device.
 *
 * @mnt: The &struct vfsmount object pointer.
 * @idx_out: Output the minor device number of the transitioned device.
 * @snap_devices: the array of snap devices.
 *
 * The device being snapshot going away makes the snapshot device dormant,
 * like a cow file on the device being snapshot does. The cow device cannot go
 * away while the snapshot device is active, see
 * __cow_dev_umount_while_active().
 *
 * Return:
 * * 0 - a device was made dormant
 * * !0 - errno indicating the error
 */
static int __handle_cow_dev_mount_nowrite(const struct vfsmount *mnt,
                                          unsigned int *idx_out,
                                          snap_device_array snap_devices)
{
        unsigned int i;
        struct snap_device *dev;

        tracer_for_each(dev, i)
        {
                if (!dev || !snap_cow_on_separate_dev(dev) ||
                    !test_bit(ACTIVE, &dev->sd_state) ||
                    tracer_read_fail_state(dev) || !dev->sd_base_dev)
                        continue;

                if (dev->sd_base_dev->bdev == mnt->mnt_sb->s_bdev) {
                        LOG_DEBUG("block device umount detected for device %d",
                                  i);
                        auto_transition_dormant(i, snap_devices);

                        *idx_out = i;
                        return 0;
                }

                if (dev->sd_cow_dev->bdev == mnt->mnt_sb->s_bdev)
                        __cow_dev_umount_while_active(dev, i);
        }

        *idx_out = 0;
        return -ENODEV;
}

/**
 * __handle_cow_dev_mount_writable() - Handles the read-write mount of a block
 *                                     device for snapshot devices with a
 *                                     separate cow device.
 *
 * @dir_name: the user-space suplied directory name of the mount.
 * @bdev: The &struct block_device that was mounted.
 * @idx_out: Output the minor device number of the first transitioned device.
 * @snap_devices: the array of snap devices.
 *
 * Every dormant or unverified snapshot device whose device being snapshot or
 * cow device is @bdev becomes active once both are mounted read-write. An
 * unverified device whose device being snapshot is mounted read-write before
 * its cow device enters the error state instead: tracing only starts when it
 * becomes active, so writes in between would be missing from its changes.
 *
 * Return:
 * * 0 - a device was transitioned
 * * !0 - errno indicating the error
 */
static int __handle_cow_dev_mount_writable(const char *dir_name,
                                           const struct block_device *bdev,
                                           unsigned int *idx_out,
                                           snap_device_array_mut snap_devices)
{
        int ret = -ENODEV, mounted, unverified, base_event;
        unsigned int i;
        struct snap_device *dev;
        struct bdev_wrapper *base_w;
        struct block_device *base;

        *idx_out = 0;
        tracer_for_each(dev, i)
        {
                if (!dev || !snap_cow_on_separate_dev(dev) ||
                    test_bit(ACTIVE, &dev->sd_state) ||
                    tracer_read_fail_state(dev))
                        continue;

                unverified = test_bit(UNVERIFIED, &dev->sd_state);
                base_w = NULL;
                if (unverified) {
                        // an unverified device has no open base device yet
                        base_w = dattobd_blkdev_by_path(dev->sd_bdev_path,
                                                        FMODE_READ, NULL);
                        if (IS_ERR(base_w))
                                continue;
                        base = base_w->bdev;
                } else if (dev->sd_base_dev) {
                        base = dev->sd_base_dev->bdev;
                } else {
                        continue;
                }

                base_event = (base == bdev);
                if (!base_event && dev->sd_cow_dev->bdev != bdev) {
                        dattobd_blkdev_put(base_w);
                        continue;
                }

                mounted = __cow_devs_mounted(base, dev);
                dattobd_blkdev_put(base_w);

                if (mounted < COW_DEVS_ALL_MOUNTED) {
                        if (unverified && base_event) {
                                LOG_ERROR(-ENODEV,
                                          "snapshotted device of unverified "
                                          "device %u mounted read-write before "
                                          "its cow device '%s'; its changes "
                                          "are incomplete, entering error "
                                          "state",
                                          i, dev->sd_cow_dev_path);
                                tracer_set_fail_state(dev, -ENODEV);
                        } else {
                                LOG_DEBUG("device %u waits for the other of "
                                          "its two devices to be mounted", i);
                        }
                        continue;
                }

                LOG_DEBUG("snapshotted device and cow device mounted for "
                          "device %u", i);
                auto_transition_active(i, dir_name, snap_devices);
                if (ret) {
                        *idx_out = i;
                        ret = 0;
                }
        }

        return ret;
}

/**
 * __cow_dev_reconcile() - Reactivates a dormant snapshot device with a
 *                         separate cow device whose device being snapshot and
 *                         cow device are both still mounted read-write, after
 *                         an umount or read-only remount failed or only
 *                         removed one of several mounts.
 *
 * @idx: the device minor number.
 * @dir_name: the user-space supplied directory name of the mount.
 */
static void __cow_dev_reconcile(unsigned int idx, const char *dir_name)
{
        struct snap_device *dev;
        snap_device_array_mut snap_devices = get_snap_device_array_mut();

        dev = snap_devices[idx];
        if (dev && snap_cow_on_separate_dev(dev) &&
            !test_bit(ACTIVE, &dev->sd_state) &&
            !test_bit(UNVERIFIED, &dev->sd_state) &&
            !tracer_read_fail_state(dev) && dev->sd_base_dev &&
            __cow_devs_mounted(dev->sd_base_dev->bdev, dev) ==
                    COW_DEVS_ALL_MOUNTED) {
                LOG_DEBUG("snapshotted device still mounted, reactivating "
                          "tracer %u", idx);
                auto_transition_active(idx, dir_name, snap_devices);
        }

        put_snap_device_array_mut(snap_devices);
}

/**
 * __handle_bdev_mount_nowrite() - Transitions a device to a dormant state
 *                                 when it is unmounted.
 *
 * @mnt: The &struct vfsmount object pointer.
 * @idx_out: Output the minor device number of the transitioned device.
 * @snap_devices: the array of snap devices.
 *
 * Return:
 * * 0 - success
 * * !0 - errno indicating the error
 */
static int __handle_bdev_mount_nowrite(const struct vfsmount *mnt,
                                unsigned int *idx_out, snap_device_array snap_devices)
{
        int ret;
        unsigned int i;
        struct snap_device *dev;
        tracer_for_each(dev, i)
        {
                if(!dev) continue;

                if (!test_bit(ACTIVE, &dev->sd_state) ||
                    tracer_read_fail_state(dev) ||
                    !dev->sd_base_dev ||
                    dev->sd_base_dev->bdev != mnt->mnt_sb->s_bdev)
                        continue;

                if (dev->sd_cow && dev->sd_cow->dfilp && mnt == dev->sd_cow->dfilp->mnt) {
                        LOG_DEBUG("block device umount detected for device %d",
                                  i);
                        auto_transition_dormant(i, snap_devices);

                        ret = 0;
                        goto out;
                }
                
        }
        i = 0;
        ret = -ENODEV;
        LOG_DEBUG("block device umount has not been detected for device");
out:
        *idx_out = i;
        return ret;
}

/**
 * __handle_bdev_mount_writable() - Transitions a dormant device to active
 *                                  on mount, if one exists.
 *
 * @dir_name: the user-space suplied directory name of the mount.
 * @bdev: The &struct block_device that stores the COW data.
 * @idx_out: Output the minor device number of the transitioned device.
 * @snap_devices: the array of snap devices.
 *
 * Return:
 * * 0 - success
 * * !0 - errno indicating the error
 */
static int __handle_bdev_mount_writable(const char *dir_name,
                                 const struct block_device *bdev,
                                 unsigned int *idx_out, snap_device_array_mut snap_devices)
{
        int ret;
        unsigned int i;
        struct snap_device *dev;
        struct bdev_wrapper *cur_bdev;

        LOG_DEBUG("ENTER %s", __func__);
        tracer_for_each(dev, i)
        {
                if(!dev) continue;

                // handled by __handle_cow_dev_mount_writable()
                if (snap_cow_on_separate_dev(dev))
                        continue;

                if (test_bit(ACTIVE, &dev->sd_state) ||
                    tracer_read_fail_state(dev)) {
                        if(test_bit(ACTIVE, &dev->sd_state))
                        {
                                LOG_DEBUG("dev IS ACTIVE %d", dev->sd_minor);
                        }
                        continue;
                }

                if (test_bit(UNVERIFIED, &dev->sd_state)) {
                        // get the block device for the unverified tracer we are
                        // looking into
                        cur_bdev = dattobd_blkdev_by_path(dev->sd_bdev_path,
                                                      FMODE_READ, NULL);
                        if (IS_ERR(cur_bdev)) {
                                cur_bdev = NULL;
                                continue;
                        }

                        // if the tracer's block device exists and matches the
                        // one being mounted perform transition
                        if (cur_bdev->bdev == bdev) {
                                LOG_DEBUG("block device mount detected for "
                                          "unverified device %d",
                                          i);
                                auto_transition_active(i, dir_name, snap_devices);
                                dattobd_blkdev_put(cur_bdev);

                                ret = 0;
                                goto out;
                        }

                        // put the block device
                        dattobd_blkdev_put(cur_bdev);

                } else if (dev->sd_base_dev && dev->sd_base_dev->bdev == bdev) {
                        LOG_DEBUG(
                                "block device mount detected for dormant device %d",
                                i);
                        auto_transition_active(i, dir_name, snap_devices);

                        ret = 0;
                        goto out;
                }
        }
        i = 0;
        ret = -ENODEV;

out:
        LOG_DEBUG("EXIT %s", __func__);
        *idx_out = i;
        return ret;
}

/**
 * handle_bdev_mount_event() - A common impl used to handle a mount event.
 *
 * @dir_name: the user-space supplied directory name of the mount.
 * @follow_flags: flags passed to the system call.cd /
 * @idx_out: Output the minor device number of the transitioned device.
 * @mount_writable: Whether the mount is writable or not.
 *
 * Return:
 * * 0 - success.
 * * !0 - errno indicating the error.
 */
int handle_bdev_mount_event(const char *dir_name, int follow_flags,
                            unsigned int *idx_out, int mount_writable)
{
        int ret = 0; 
        int lookup_flags = 0; // init_umount LOOKUP_MOUNTPOINT;
        struct path path;
        struct block_device *bdev;

        LOG_DEBUG("ENTER %s", __func__);

        if (!(follow_flags & UMOUNT_NOFOLLOW))
                lookup_flags |= LOOKUP_FOLLOW;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5,5,0)
        ret = kern_path(dir_name, lookup_flags, &path);
#else
        ret = user_path_at(AT_FDCWD, dir_name, lookup_flags, &path);
#endif //LINUX_VERSION_CODE
        if (ret) {
                LOG_DEBUG("error finding path");
                goto out_nopath;
        }

        LOG_DEBUG("path->dentry: %s, path->mnt->mnt_root: %s", path.dentry->d_name.name, path.mnt->mnt_root->d_name.name);

        if (path.dentry != path.mnt->mnt_root) {
                // path specified isn't a mount point
                ret = -ENODEV;
                LOG_DEBUG("path specified isn't a mount point %s", dir_name);
        
                goto out;
        }

        bdev = path.mnt->mnt_sb->s_bdev;        
        if (!bdev) {
                LOG_DEBUG("path specified isn't mounted on a block device");
                ret = -ENODEV;
                goto out;
        }

        if (!mount_writable){
                snap_device_array snap_devices = get_snap_device_array();
                ret = __handle_bdev_mount_nowrite(path.mnt, idx_out, snap_devices);
                if (ret)
                        ret = __handle_cow_dev_mount_nowrite(path.mnt, idx_out,
                                                             snap_devices);
                put_snap_device_array(snap_devices);
        }else{
                unsigned int cow_dev_idx;
                int cow_dev_ret;
                snap_device_array_mut snap_devices = get_snap_device_array_mut();
                ret = __handle_bdev_mount_writable(dir_name, bdev, idx_out, snap_devices);
                cow_dev_ret = __handle_cow_dev_mount_writable(
                        dir_name, bdev, &cow_dev_idx, snap_devices);
                if (ret && !cow_dev_ret) {
                        *idx_out = cow_dev_idx;
                        ret = 0;
                }
                put_snap_device_array_mut(snap_devices);
        }
        if (ret) {
                // no block device found that matched an incremental
                LOG_DEBUG("no block device found that matched an incremental %s", dir_name);
                goto out;
        }

        path_put(&path);
        return ret;
out:
        path_put(&path);
out_nopath:
        *idx_out = 0;
        return ret;
}

/**
 * post_umount_check() - Checks to make sure umount succeeded and the driver
 *                       is in a good state.
 *
 * @dormant_ret: the return value from transitioning to dormant.
 * @umount_ret: the return value from the original umount call.
 * @idx: the device minor number.
 * @dir_name: the user-space supplied directory name of the mount.
 */
void post_umount_check(int dormant_ret, int umount_ret, unsigned int idx,
                       const char *dir_name)
{
        struct snap_device *dev;
        struct super_block *sb;
        snap_device_array_mut snap_devices = NULL;

        LOG_DEBUG("ENTER %s", __func__);
        // if we didn't do anything or failed, just return
        if (dormant_ret) {
                LOG_DEBUG("EXIT %s, dormant_ret", __func__);
                return;
        }

        snap_devices = get_snap_device_array_mut();

        dev = snap_devices[idx];

        // with a separate cow device: once the umount is done, reactivate if
        // the snapshotted device is still (or again) mounted read-write
        if (dev && snap_cow_on_separate_dev(dev)) {
                put_snap_device_array_mut(snap_devices);
                if (!umount_ret)
                        task_work_flush();
                __cow_dev_reconcile(idx, dir_name);
                LOG_DEBUG("EXIT %s", __func__);
                return;
        }

        // if we successfully went dormant, but the umount call failed,
        // reactivate
        if (umount_ret) {
                struct bdev_wrapper *bdev_w;
                bdev_w = dattobd_blkdev_by_path(dev->sd_bdev_path, FMODE_READ, NULL);
                if (IS_ERR_OR_NULL(bdev_w)) {
                        LOG_DEBUG("device gone, moving to error state");
                        tracer_set_fail_state(dev, -ENODEV);
                        put_snap_device_array_mut(snap_devices);
                        return;
                }

                dattobd_blkdev_put(bdev_w);

                LOG_DEBUG("umount call failed, reactivating tracer %u", idx);
                auto_transition_active(idx, dir_name, snap_devices);
                put_snap_device_array_mut(snap_devices);
                return;
        }

        put_snap_device_array_mut(snap_devices);

        // force the umount operation to complete synchronously
        task_work_flush();

        // if we went dormant, but the block device is still mounted somewhere,
        // goto fail state
        sb = dattobd_get_super(dev->sd_base_dev->bdev);
        if (sb) {
                if (!(sb->s_flags & MS_RDONLY)) {
                        LOG_ERROR(
                                -EIO,
                                "device still mounted after umounting cow file's "
                                "file-system. entering error state");
                        tracer_set_fail_state(dev, -EIO);
                        dattobd_drop_super(sb);
                        return;
                }
                dattobd_drop_super(sb);
        }

        LOG_DEBUG("EXIT %s", __func__);
}
