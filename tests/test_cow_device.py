#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only

#
# Tests for keeping the cow file on a separate block device (the cow device)
# instead of on the block device being snapshot.
#

import errno
import json
import os
import shutil
import subprocess
import tempfile
import unittest

import dattobd
import kmod
import util

# sd_state bits
SNAPSHOT = 1
ACTIVE = 2
UNVERIFIED = 4

DBDCTL = "../app/dbdctl"
UPDATE_IMG = "../utils/update-img"


def loop_attach(path):
    out = subprocess.check_output(["losetup", "-f", "--show", path], timeout=10)
    return out.decode("utf-8").strip()


def mount_options(path):
    """Mount options of the file system mounted at path, None if none."""
    path = os.path.realpath(path)
    found = None
    with open("/proc/self/mounts") as f:
        for line in f:
            fields = line.split()
            if fields[1] == path:
                found = fields[3].split(",")
    return found


@unittest.skipUnless(os.geteuid() == 0, "Must be run as root")
class TestCowDevice(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.kmod = kmod.Module("../src/dattobd.ko")
        cls.kmod.load(debug=1)

        cls.tmp = tempfile.mkdtemp(prefix="dattobd-cowdev-")
        cls.loops = []

        # sparse images: device to snapshot, cow device, another device
        cls.device, cls.mount = cls._make_fs("base", 128)
        cls.cow_dev, cls.cow_mount = cls._make_fs("cow", 256)
        cls.other_dev, cls.other_mount = cls._make_fs("other", 64)

        cls.snap_mount = os.path.join(cls.tmp, "snap")
        os.makedirs(cls.snap_mount)

    @classmethod
    def _make_fs(cls, name, size_mb):
        image = os.path.join(cls.tmp, name + ".img")
        with open(image, "wb") as f:
            f.truncate(size_mb * 1024 * 1024)
        device = loop_attach(image)
        cls.loops.append(device)
        util.mkfs(device)
        mount = os.path.join(cls.tmp, name)
        os.makedirs(mount)
        util.mount(device, mount)
        return device, mount

    @classmethod
    def tearDownClass(cls):
        # a minor a failed test left behind is destroyed while active
        for minor in (1, 2):
            if dattobd.info(minor) is not None:
                cls._mount_all_rw()
                util.settle()
                dattobd.destroy(minor)
        for mount in (cls.snap_mount, cls.mount, cls.cow_mount, cls.other_mount):
            if mount_options(mount) is not None:
                util.unmount(mount)
        for device in cls.loops:
            util.loop_destroy(device)
        shutil.rmtree(cls.tmp)
        cls.kmod.unload()

    def setUp(self):
        self.minor = 1
        self.minor2 = 2
        self.snap_device = "/dev/datto{}".format(self.minor)
        self.cow_file = os.path.join(self.cow_mount, "cow.snap")
        self.testfile = os.path.join(self.mount, "testfile")
        self.snapfile = os.path.join(self.snap_mount, "testfile")

        # every test starts with all three file systems mounted read-write
        # and empty, whatever the test before it left
        self._mount_all_rw()
        for mount in (self.mount, self.cow_mount, self.other_mount):
            for name in os.listdir(mount):
                if name != "lost+found":
                    os.remove(os.path.join(mount, name))
        os.sync()

    @classmethod
    def _mount_all_rw(cls):
        for device, mount in ((cls.device, cls.mount),
                              (cls.cow_dev, cls.cow_mount),
                              (cls.other_dev, cls.other_mount)):
            opts = mount_options(mount)
            if opts is None:
                util.mount(device, mount)
            elif "ro" in opts:
                util.mount(device, mount, opts="remount,rw")

    def _destroy(self, minor):
        # Mount everything read-write first, so that the minor is active or
        # unverified: destroying a dormant minor is not supported (see the
        # skipped tests in test_destroy.py).
        if dattobd.info(minor) is None:
            return
        self._mount_all_rw()
        util.settle()
        self.assertEqual(dattobd.destroy(minor), 0)

    def _write(self, path, data):
        with open(path, "w") as f:
            f.write(data)
        os.sync()

    def _state(self, minor=None):
        info = dattobd.info(self.minor if minor is None else minor)
        self.assertIsNotNone(info)
        return info["state"], info["error"]

    def _proc_entry(self, minor):
        with open("/proc/datto-info") as f:
            devices = json.load(f)["devices"]
        for dev in devices:
            if dev["minor"] == minor:
                return dev
        return None

    def _snapshot_md5(self, name="testfile"):
        util.mount(self.snap_device, self.snap_mount, opts="ro")
        try:
            path = os.path.join(self.snap_mount, name)
            return util.md5sum(path) if os.path.exists(path) else None
        finally:
            util.unmount(self.snap_mount)

    def _setup(self, cow_file=None, minor=None, device=None):
        minor = self.minor if minor is None else minor
        ret = dattobd.setup_cow_dev(minor, device or self.device,
                                    cow_file or self.cow_file, self.cow_dev)
        self.assertEqual(ret, 0)
        self.addCleanup(self._destroy, minor)

    # setup and snapshot data

    def test_setup_snapshot_on_cow_device(self):
        self._write(self.testfile, "The quick brown fox")
        md5_orig = util.md5sum(self.testfile)

        self._setup()
        self.assertTrue(os.path.isfile(self.cow_file))
        self.assertFalse(os.path.exists(os.path.join(self.mount, "cow.snap")))

        self._write(self.testfile, "jumps over the lazy dog")
        self._write(os.path.join(self.mount, "newfile"), "new")

        self.assertEqual(self._snapshot_md5(), md5_orig)
        self.assertIsNone(self._snapshot_md5("newfile"))

        info = dattobd.info(self.minor)
        self.assertEqual(info["state"], SNAPSHOT | ACTIVE)
        self.assertEqual(info["error"], 0)
        self.assertEqual(info["bdev"], self.device)
        self.assertEqual(info["cow"], "/cow.snap")

        cinfo = dattobd.cow_dev_info(self.minor)
        self.assertEqual(cinfo["cow_dev"], self.cow_dev)
        self.assertEqual(cinfo["cow"], self.cow_file)

        entry = self._proc_entry(self.minor)
        self.assertEqual(entry["cow_device"], self.cow_dev)
        self.assertEqual(entry["cow_file_absolute"], self.cow_file)
        self.assertEqual(entry["cow_file"], "/cow.snap")
        self.assertEqual(entry["block_device"], self.device)

    def test_track_writes(self):
        self._setup()
        os.sync()
        start_nr = dattobd.info(self.minor)["nr_changed_blocks"]

        util.dd("/dev/urandom", self.testfile, 4, bs="1M")
        os.sync()

        self.assertGreater(dattobd.info(self.minor)["nr_changed_blocks"], start_nr)

    def test_default_is_snapshotted_device(self):
        # no cow device (NULL or empty) behaves as setup-snapshot
        for cow_dev in (None, ""):
            cow_file = os.path.join(self.mount, "cow.snap")
            ret = dattobd.setup_cow_dev(self.minor, self.device, cow_file, cow_dev)
            self.assertEqual(ret, 0)

            self.assertTrue(os.path.isfile(cow_file))
            self.assertEqual(dattobd.info(self.minor)["cow"], "/cow.snap")
            cinfo = dattobd.cow_dev_info(self.minor)
            self.assertEqual(cinfo["cow_dev"], "")
            self.assertEqual(cinfo["cow"], "")
            entry = self._proc_entry(self.minor)
            self.assertNotIn("cow_device", entry)
            self.assertNotIn("cow_file_absolute", entry)

            self.assertEqual(dattobd.destroy(self.minor), 0)

    def test_two_snapshots_share_cow_device(self):
        self._write(self.testfile, "first device")
        otherfile = os.path.join(self.other_mount, "testfile")
        self._write(otherfile, "second device")
        md5_orig = util.md5sum(self.testfile)

        self._setup()
        self._setup(cow_file=os.path.join(self.cow_mount, "cow2.snap"),
                    minor=self.minor2, device=self.other_dev)

        self._write(self.testfile, "changed")
        self._write(otherfile, "changed too")

        self.assertEqual(self._state(), (SNAPSHOT | ACTIVE, 0))
        self.assertEqual(self._state(self.minor2), (SNAPSHOT | ACTIVE, 0))
        self.assertEqual(self._snapshot_md5(), md5_orig)

    # rejected setups

    def test_reject_cow_device_is_snapshotted_device(self):
        ret = dattobd.setup_cow_dev(self.minor, self.device,
                                    os.path.join(self.mount, "cow.snap"), self.device)
        self.assertEqual(ret, errno.EINVAL)
        self.assertIsNone(dattobd.info(self.minor))

    def test_reject_cow_file_not_on_cow_device(self):
        cow_file = os.path.join(self.mount, "cow.snap")
        ret = dattobd.setup_cow_dev(self.minor, self.device, cow_file, self.cow_dev)
        self.assertEqual(ret, errno.EINVAL)
        self.assertIsNone(dattobd.info(self.minor))
        self.assertFalse(os.path.exists(cow_file))

    def test_reject_cow_device_not_mounted(self):
        util.unmount(self.cow_mount)
        ret = dattobd.setup_cow_dev(self.minor, self.device, self.cow_file, self.cow_dev)
        self.assertEqual(ret, errno.EINVAL)
        self.assertIsNone(dattobd.info(self.minor))

    def test_reject_cow_device_mounted_read_only(self):
        util.mount(self.cow_dev, self.cow_mount, opts="remount,ro")
        ret = dattobd.setup_cow_dev(self.minor, self.device, self.cow_file, self.cow_dev)
        self.assertNotEqual(ret, 0)
        self.assertIsNone(dattobd.info(self.minor))

    def test_reject_missing_cow_device(self):
        ret = dattobd.setup_cow_dev(self.minor, self.device, self.cow_file,
                                    "/dev/dattobd-no-such-device")
        self.assertNotEqual(ret, 0)
        self.assertIsNone(dattobd.info(self.minor))

    def test_reject_cow_device_that_is_traced(self):
        # the cow device is snapshot by another minor
        ret = dattobd.setup(self.minor2, self.cow_dev,
                            os.path.join(self.cow_mount, "other.snap"))
        self.assertEqual(ret, 0)
        self.addCleanup(self._destroy, self.minor2)

        ret = dattobd.setup_cow_dev(self.minor, self.device, self.cow_file, self.cow_dev)
        self.assertEqual(ret, errno.EINVAL)
        self.assertIsNone(dattobd.info(self.minor))

    def test_reject_tracing_a_cow_device(self):
        # snapshotting a device that holds another minor's cow file
        self._setup()
        ret = dattobd.setup(self.minor2, self.cow_dev,
                            os.path.join(self.cow_mount, "other.snap"))
        self.assertEqual(ret, errno.EINVAL)
        self.assertIsNone(dattobd.info(self.minor2))

    def test_reject_relative_cow_path_on_reload(self):
        util.unmount(self.mount)
        ret = dattobd.reload_snapshot_cow_dev(self.minor, self.device, "cow.snap",
                                              self.cow_dev)
        self.assertEqual(ret, errno.EINVAL)
        self.assertIsNone(dattobd.info(self.minor))

    # transitions

    def test_transitions_move_cow_file(self):
        self._setup()

        self.assertEqual(dattobd.transition_to_incremental(self.minor), 0)
        self.assertEqual(self._state(), (ACTIVE, 0))
        self.assertEqual(dattobd.cow_dev_info(self.minor)["cow"], self.cow_file)

        # to snapshot, new cow file on the cow device
        cow2 = os.path.join(self.cow_mount, "cow2.snap")
        self._write(self.testfile, "before second snapshot")
        md5_orig = util.md5sum(self.testfile)
        self.assertEqual(dattobd.transition_to_snapshot_cow_dev(self.minor, cow2, self.cow_dev), 0)
        self.assertEqual(self._state(), (SNAPSHOT | ACTIVE, 0))
        self.assertEqual(dattobd.info(self.minor)["seqid"], 2)
        self.assertEqual(dattobd.cow_dev_info(self.minor)["cow"], cow2)
        # the incremental's cow file is kept for update-img
        self.assertTrue(os.path.isfile(self.cow_file))
        self._write(self.testfile, "after second snapshot")
        self.assertEqual(self._snapshot_md5(), md5_orig)

        # to snapshot without a cow device: the cow file moves to the
        # snapshotted device
        self.assertEqual(dattobd.transition_to_incremental(self.minor), 0)
        cow3 = os.path.join(self.mount, "cow3.snap")
        self.assertEqual(dattobd.transition_to_snapshot(self.minor, cow3), 0)
        self.assertEqual(self._state(), (SNAPSHOT | ACTIVE, 0))
        self.assertEqual(dattobd.cow_dev_info(self.minor)["cow_dev"], "")
        self.assertNotIn("cow_device", self._proc_entry(self.minor))
        self.assertTrue(os.path.isfile(cow3))

        # and back to the cow device
        self.assertEqual(dattobd.transition_to_incremental(self.minor), 0)
        cow4 = os.path.join(self.cow_mount, "cow4.snap")
        md5_orig = util.md5sum(self.testfile)
        self.assertEqual(dattobd.transition_to_snapshot_cow_dev(self.minor, cow4, self.cow_dev), 0)
        self.assertEqual(dattobd.cow_dev_info(self.minor)["cow"], cow4)
        self._write(self.testfile, "after fourth snapshot")
        self.assertEqual(self._snapshot_md5(), md5_orig)

    def test_transition_without_cow_device_rejects_file_on_cow_device(self):
        self._setup()
        self.assertEqual(dattobd.transition_to_incremental(self.minor), 0)

        cow2 = os.path.join(self.cow_mount, "cow2.snap")
        self.assertEqual(dattobd.transition_to_snapshot(self.minor, cow2), errno.EINVAL)
        # still the incremental, still on the cow device
        self.assertEqual(self._state(), (ACTIVE, 0))
        self.assertEqual(dattobd.cow_dev_info(self.minor)["cow"], self.cow_file)

    def test_transition_from_snapshotted_device_to_cow_device(self):
        cow_file = os.path.join(self.mount, "cow.snap")
        self.assertEqual(dattobd.setup(self.minor, self.device, cow_file), 0)
        self.addCleanup(self._destroy, self.minor)
        self.assertEqual(dattobd.transition_to_incremental(self.minor), 0)

        self._write(self.testfile, "orig")
        md5_orig = util.md5sum(self.testfile)
        self.assertEqual(dattobd.transition_to_snapshot_cow_dev(self.minor, self.cow_file, self.cow_dev), 0)
        self.assertEqual(dattobd.cow_dev_info(self.minor)["cow_dev"], self.cow_dev)
        self._write(self.testfile, "changed")
        self.assertEqual(self._snapshot_md5(), md5_orig)

    @unittest.skipUnless(os.path.isfile(UPDATE_IMG), "update-img not built")
    def test_incremental_backup_with_update_img(self):
        image = os.path.join(self.cow_mount, "backup.img")
        util.dd("/dev/urandom", self.testfile, 8, bs="1M")

        # full backup from the first snapshot
        self._setup()
        util.dd(self.snap_device, image, 128, bs="1M")

        # changes tracked as an incremental, then the next snapshot
        self.assertEqual(dattobd.transition_to_incremental(self.minor), 0)
        util.dd("/dev/urandom", self.testfile, 2, bs="1M", conv="notrunc", seek=3)
        util.dd("/dev/urandom", os.path.join(self.mount, "newfile"), 4, bs="1M")
        os.sync()
        cow2 = os.path.join(self.cow_mount, "cow2.snap")
        self.assertEqual(dattobd.transition_to_snapshot_cow_dev(self.minor, cow2, self.cow_dev), 0)

        subprocess.check_call([UPDATE_IMG, self.snap_device, self.cow_file, image], timeout=60)
        self.assertEqual(util.md5sum(image), util.md5sum(self.snap_device))

    # dormant / active when the devices are unmounted and mounted again

    def test_dormant_on_snapshotted_device_umount(self):
        self._write(self.testfile, "orig")
        md5_orig = util.md5sum(self.testfile)
        self._setup()
        self._write(self.testfile, "changed")

        util.unmount(self.mount)
        self.assertEqual(self._state(), (SNAPSHOT, 0))
        self.assertTrue(os.path.isfile(self.cow_file))

        util.mount(self.device, self.mount)
        self.assertEqual(self._state(), (SNAPSHOT | ACTIVE, 0))
        self.assertEqual(self._snapshot_md5(), md5_orig)

    def test_dormant_incremental_on_snapshotted_device_umount(self):
        self._setup()
        self.assertEqual(dattobd.transition_to_incremental(self.minor), 0)

        util.unmount(self.mount)
        self.assertEqual(self._state(), (0, 0))
        util.mount(self.device, self.mount)
        self.assertEqual(self._state(), (ACTIVE, 0))

    def test_dormant_on_snapshotted_device_remount_ro(self):
        self._setup()

        util.mount(self.device, self.mount, opts="remount,ro")
        self.assertEqual(self._state(), (SNAPSHOT, 0))
        util.mount(self.device, self.mount, opts="remount,rw")
        self.assertEqual(self._state(), (SNAPSHOT | ACTIVE, 0))

    def test_cow_device_umount_after_snapshotted_device(self):
        self._write(self.testfile, "orig")
        md5_orig = util.md5sum(self.testfile)
        self._setup()
        self._write(self.testfile, "changed")

        util.unmount(self.mount)
        util.unmount(self.cow_mount)
        self.assertEqual(self._state(), (SNAPSHOT, 0))

        # one of the two mounted is not enough
        util.mount(self.cow_dev, self.cow_mount)
        self.assertEqual(self._state(), (SNAPSHOT, 0))
        util.mount(self.device, self.mount)
        self.assertEqual(self._state(), (SNAPSHOT | ACTIVE, 0))
        self.assertEqual(self._snapshot_md5(), md5_orig)

    def test_snapshotted_device_mounted_before_cow_device(self):
        # writes while dormant are kept until the cow device is back
        self._write(self.testfile, "orig")
        md5_orig = util.md5sum(self.testfile)
        self._setup()

        util.unmount(self.mount)
        util.unmount(self.cow_mount)
        util.mount(self.device, self.mount)
        self.assertEqual(self._state(), (SNAPSHOT, 0))
        self._write(self.testfile, "changed while dormant")

        util.mount(self.cow_dev, self.cow_mount)
        self.assertEqual(self._state(), (SNAPSHOT | ACTIVE, 0))
        self.assertEqual(self._snapshot_md5(), md5_orig)

    def _assert_cow_device_busy(self, state):
        # umount and read-only remount of the cow device both fail with EBUSY
        # while the snapshot device is active, which stays active
        for cmd in (["umount", self.cow_mount],
                    ["mount", "-o", "remount,ro", self.cow_dev, self.cow_mount]):
            res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                 timeout=20)
            self.assertNotEqual(res.returncode, 0, cmd)
            self.assertIn("busy", res.stderr.decode("utf-8"), cmd)
            self.assertEqual(self._state(), (state, 0))
            self.assertIn("rw", mount_options(self.cow_mount))

    def test_cow_device_umount_while_active(self):
        self._write(self.testfile, "orig")
        md5_orig = util.md5sum(self.testfile)
        self._setup()

        self._assert_cow_device_busy(SNAPSHOT | ACTIVE)

        # still tracking: the snapshot keeps the data from before the writes
        self._write(self.testfile, "changed after the refused umount")
        self.assertEqual(self._snapshot_md5(), md5_orig)

    def test_cow_device_umount_while_active_incremental(self):
        self._setup()
        self.assertEqual(dattobd.transition_to_incremental(self.minor), 0)
        start_nr = dattobd.info(self.minor)["nr_changed_blocks"]

        self._assert_cow_device_busy(ACTIVE)

        util.dd("/dev/urandom", self.testfile, 1, bs="1M")
        os.sync()
        self.assertGreater(dattobd.info(self.minor)["nr_changed_blocks"], start_nr)

    # reload, as after a reboot
    #
    # A cow file left by a dormant minor only exists after a real reboot
    # (destroying a dormant minor is not supported), so these tests reload
    # with a cow file that does not exist: they check when the activation is
    # attempted, not the activation itself.

    def _reload_unmounted(self, snapshot=True):
        util.unmount(self.mount)
        util.unmount(self.cow_mount)
        reload = (dattobd.reload_snapshot_cow_dev if snapshot
                  else dattobd.reload_incremental_cow_dev)
        self.assertEqual(reload(self.minor, self.device, self.cow_file, self.cow_dev), 0)
        self.addCleanup(self._destroy, self.minor)

    def test_reload_snapshot(self):
        self._reload_unmounted()
        self.assertEqual(self._state(), (SNAPSHOT | UNVERIFIED, 0))
        info = dattobd.info(self.minor)
        self.assertEqual(info["bdev"], self.device)
        self.assertEqual(info["cow"], self.cow_file)
        cinfo = dattobd.cow_dev_info(self.minor)
        self.assertEqual(cinfo["cow_dev"], self.cow_dev)
        self.assertEqual(cinfo["cow"], self.cow_file)
        self.assertEqual(self._proc_entry(self.minor)["cow_device"], self.cow_dev)

        # activation needs both devices mounted read-write
        util.mount(self.cow_dev, self.cow_mount)
        self.assertEqual(self._state(), (SNAPSHOT | UNVERIFIED, 0))
        util.mount(self.device, self.mount)
        state, error = self._state()
        self.assertEqual(state, SNAPSHOT | UNVERIFIED)
        self.assertEqual(error, -errno.ENOENT)

        # a failed activation keeps the cow device
        self.assertEqual(dattobd.cow_dev_info(self.minor)["cow_dev"], self.cow_dev)
        self.assertEqual(self._proc_entry(self.minor)["cow_device"], self.cow_dev)

    def test_reload_incremental(self):
        self._reload_unmounted(snapshot=False)
        self.assertEqual(self._state(), (UNVERIFIED, 0))
        self.assertEqual(dattobd.cow_dev_info(self.minor)["cow_dev"], self.cow_dev)

    def test_reload_snapshotted_device_mounted_rw_before_cow_device(self):
        self._reload_unmounted(snapshot=False)

        # writes before the cow device is mounted could not be tracked
        util.mount(self.device, self.mount)
        self.assertEqual(self._state(), (UNVERIFIED, -errno.ENODEV))
        util.mount(self.cow_dev, self.cow_mount)
        self.assertEqual(self._state(), (UNVERIFIED, -errno.ENODEV))

    def test_reload_snapshotted_device_mounted_ro_before_cow_device(self):
        self._reload_unmounted(snapshot=False)

        # read-only is fine, nothing to track
        util.mount(self.device, self.mount, opts="ro")
        self.assertEqual(self._state(), (UNVERIFIED, 0))
        util.mount(self.cow_dev, self.cow_mount)
        self.assertEqual(self._state(), (UNVERIFIED, 0))
        # read-write: activation is attempted
        util.mount(self.device, self.mount, opts="remount,rw")
        self.assertEqual(self._state(), (UNVERIFIED, -errno.ENOENT))

    # command line

    @unittest.skipUnless(os.path.isfile(DBDCTL), "dbdctl not built")
    def test_dbdctl_cow_device_option(self):
        out = subprocess.run([DBDCTL, "help"], stdout=subprocess.PIPE, timeout=10).stdout.decode("utf-8")
        self.assertIn("[-d <cow device>]", out)
        self.assertIn("defaults to the block device being snapshot", out)

        subprocess.check_call([DBDCTL, "setup-snapshot", "-d", self.cow_dev, self.device,
                               self.cow_file, str(self.minor)], timeout=20)
        self.addCleanup(self._destroy, self.minor)
        util.settle()
        self.assertEqual(dattobd.cow_dev_info(self.minor)["cow_dev"], self.cow_dev)

        subprocess.check_call([DBDCTL, "transition-to-incremental", str(self.minor)], timeout=20)
        util.settle()
        cow2 = os.path.join(self.cow_mount, "cow2.snap")
        subprocess.check_call([DBDCTL, "transition-to-snapshot", "-d", self.cow_dev, cow2,
                               str(self.minor)], timeout=20)
        util.settle()
        self.assertEqual(dattobd.cow_dev_info(self.minor)["cow"], cow2)


if __name__ == "__main__":
    unittest.main()
