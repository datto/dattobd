// SPDX-License-Identifier: LGPL-2.1-or-later

/*
 * Copyright (C) 2015 Datto Inc.
 */

#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include "libdattobd.h"

int dattobd_setup_snapshot(unsigned int minor, char *bdev, char *cow, unsigned long fallocated_space, unsigned long cache_size){
	int fd, ret;
	struct setup_params sp;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	sp.minor = minor;
	sp.bdev = bdev;
	sp.cow = cow;
	sp.fallocated_space = fallocated_space;
	sp.cache_size = cache_size;

	ret = ioctl(fd, IOCTL_SETUP_SNAP, &sp);

	close(fd);
	return ret;
}

int dattobd_reload_snapshot(unsigned int minor, char *bdev, char *cow, unsigned long cache_size){
	int fd, ret;
	struct reload_params rp;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	rp.minor = minor;
	rp.bdev = bdev;
	rp.cow = cow;
	rp.cache_size = cache_size;

	ret = ioctl(fd, IOCTL_RELOAD_SNAP, &rp);

	close(fd);
	return ret;
}

int dattobd_reload_incremental(unsigned int minor, char *bdev, char *cow, unsigned long cache_size){
	int fd, ret;
	struct reload_params rp;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	rp.minor = minor;
	rp.bdev = bdev;
	rp.cow = cow;
	rp.cache_size = cache_size;

	ret = ioctl(fd, IOCTL_RELOAD_INC, &rp);

	close(fd);
	return ret;
}

int dattobd_destroy(unsigned int minor){
	int fd, ret;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	ret = ioctl(fd, IOCTL_DESTROY, &minor);

	close(fd);
	return ret;
}

int dattobd_transition_incremental(unsigned int minor){
	int fd, ret;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	ret = ioctl(fd, IOCTL_TRANSITION_INC, &minor);

	close(fd);
	return ret;
}

int dattobd_transition_snapshot(unsigned int minor, char *cow, unsigned long fallocated_space){
	int fd, ret;
	struct transition_snap_params tp;

	tp.minor = minor;
	tp.cow = cow;
	tp.fallocated_space = fallocated_space;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	ret = ioctl(fd, IOCTL_TRANSITION_SNAP, &tp);

	close(fd);
	return ret;
}

int dattobd_reconfigure(unsigned int minor, unsigned long cache_size){
	int fd, ret;
	struct reconfigure_params rp;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	rp.minor = minor;
	rp.cache_size = cache_size;

	ret = ioctl(fd, IOCTL_RECONFIGURE, &rp);

	close(fd);
	return ret;
}

int dattobd_info(unsigned int minor, struct dattobd_info *info){
	int fd, ret;

	if(!info){
		errno = EINVAL;
		return -1;
	}

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	info->minor = minor;

	ret = ioctl(fd, IOCTL_DATTOBD_INFO, info);

	close(fd);
	return ret;
}

int dattobd_get_free_minor(void){
	int fd, ret, minor;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	ret = ioctl(fd, IOCTL_GET_FREE, &minor);

	close(fd);

	if(!ret) return minor;
	return ret;
}

int dattobd_expand_cow_file(unsigned int minor, uint64_t size){
	int fd, ret;
	struct expand_cow_file_params params = {
		.size = size,
		.minor = minor
	};

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	ret = ioctl(fd, IOCTL_EXPAND_COW_FILE, &params);

	close(fd);
	return ret;
}

int dattobd_reconfigure_auto_expand(unsigned int minor, uint64_t step_size, uint64_t reserved_space){
	int fd, ret;
	struct reconfigure_auto_expand_params params = {
		.step_size = step_size,
		.reserved_space = reserved_space,
		.minor = minor
	};

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	ret = ioctl(fd, IOCTL_RECONFIGURE_AUTO_EXPAND, &params);

	close(fd);
	return ret;
}

/*
 * The *_cow_dev variants take the block device holding the cow file. A NULL
 * cow_dev keeps the cow file on the block device being snapshot, as the
 * functions above do. With a cow_dev, the cow file is given as an absolute
 * path to a file on that device.
 */

int dattobd_setup_snapshot_cow_dev(unsigned int minor, char *bdev, char *cow, char *cow_dev, unsigned long fallocated_space, unsigned long cache_size){
	int fd, ret;
	struct setup_cow_dev_params sp;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	sp.minor = minor;
	sp.bdev = bdev;
	sp.cow = cow;
	sp.cow_dev = cow_dev;
	sp.fallocated_space = fallocated_space;
	sp.cache_size = cache_size;

	ret = ioctl(fd, IOCTL_SETUP_SNAP_COW_DEV, &sp);

	close(fd);
	return ret;
}

int dattobd_reload_snapshot_cow_dev(unsigned int minor, char *bdev, char *cow, char *cow_dev, unsigned long cache_size){
	int fd, ret;
	struct reload_cow_dev_params rp;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	rp.minor = minor;
	rp.bdev = bdev;
	rp.cow = cow;
	rp.cow_dev = cow_dev;
	rp.cache_size = cache_size;

	ret = ioctl(fd, IOCTL_RELOAD_SNAP_COW_DEV, &rp);

	close(fd);
	return ret;
}

int dattobd_reload_incremental_cow_dev(unsigned int minor, char *bdev, char *cow, char *cow_dev, unsigned long cache_size){
	int fd, ret;
	struct reload_cow_dev_params rp;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	rp.minor = minor;
	rp.bdev = bdev;
	rp.cow = cow;
	rp.cow_dev = cow_dev;
	rp.cache_size = cache_size;

	ret = ioctl(fd, IOCTL_RELOAD_INC_COW_DEV, &rp);

	close(fd);
	return ret;
}

int dattobd_transition_snapshot_cow_dev(unsigned int minor, char *cow, char *cow_dev, unsigned long fallocated_space){
	int fd, ret;
	struct transition_snap_cow_dev_params tp;

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	tp.minor = minor;
	tp.cow = cow;
	tp.cow_dev = cow_dev;
	tp.fallocated_space = fallocated_space;

	ret = ioctl(fd, IOCTL_TRANSITION_SNAP_COW_DEV, &tp);

	close(fd);
	return ret;
}

int dattobd_cow_dev_info(unsigned int minor, struct dattobd_cow_dev_info *info){
	int fd, ret;

	if(!info){
		errno = EINVAL;
		return -1;
	}

	fd = open("/dev/datto-ctl", O_RDONLY);
	if(fd < 0) return -1;

	info->minor = minor;

	ret = ioctl(fd, IOCTL_COW_DEV_INFO, info);

	close(fd);
	return ret;
}
