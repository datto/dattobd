/* SPDX-License-Identifier: GPL-2.0-only WITH Linux-syscall-note */

/*
 * Copyright (C) 2015-2022 Datto Inc.
 */

#ifndef DATTOBD_H_
#define DATTOBD_H_

#ifndef __KERNEL__
#include <stdint.h>
#endif

#include <linux/ioctl.h>
#include <linux/limits.h>
#include <linux/types.h>

#define DATTOBD_VERSION "0.12.2"
#define DATTO_IOCTL_MAGIC 0x91

struct setup_params {
        char *bdev; // name of block device to snapshot
        char *cow; // name of cow file for snapshot
        unsigned long fallocated_space; // space allocated to the cow file (in
                                        // megabytes)
        unsigned long cache_size; // maximum cache size (in bytes)
        unsigned int minor; // requested minor number of the device
};

struct reload_params {
        char *bdev; // name of block device to snapshot
        char *cow; // name of cow file for snapshot
        unsigned long cache_size; // maximum cache size (in bytes)
        unsigned int minor; // requested minor number of the device
};

struct transition_snap_params {
        char *cow; // name of cow file for snapshot
        unsigned long fallocated_space; // space allocated to the cow file (in
                                        // bytes)
        unsigned int minor; // requested minor
};

/*
 * The *_cow_dev_params structs are used by the *_COW_DEV ioctls. They take an
 * optional block device holding the cow file. When cow_dev is NULL the cow file
 * is on the device being snapshot, exactly as with the ioctls without a cow
 * device. Otherwise the cow file must be given as an absolute path to a file
 * on cow_dev, which must be another block device than the one being snapshot.
 */
struct setup_cow_dev_params {
        char *bdev; // name of block device to snapshot
        char *cow; // name of cow file for snapshot
        char *cow_dev; // name of block device holding the cow file, or NULL
        unsigned long fallocated_space; // space allocated to the cow file (in
                                        // megabytes)
        unsigned long cache_size; // maximum cache size (in bytes)
        unsigned int minor; // requested minor number of the device
};

struct reload_cow_dev_params {
        char *bdev; // name of block device to snapshot
        char *cow; // name of cow file for snapshot
        char *cow_dev; // name of block device holding the cow file, or NULL
        unsigned long cache_size; // maximum cache size (in bytes)
        unsigned int minor; // requested minor number of the device
};

struct transition_snap_cow_dev_params {
        char *cow; // name of cow file for snapshot
        char *cow_dev; // name of block device holding the cow file, or NULL
        unsigned long fallocated_space; // space allocated to the cow file (in
                                        // megabytes)
        unsigned int minor; // requested minor
};

struct reconfigure_params {
        unsigned long cache_size; // maximum cache size (in bytes)
        unsigned int minor; // requested minor number of the device
};

struct expand_cow_file_params {
        uint64_t size; // size in mib

        unsigned int minor; // minor to extend
};

struct reconfigure_auto_expand_params {
        uint64_t step_size; // step size in mib
        uint64_t reserved_space; // reserved space in mib

        unsigned int minor; // minor to configure
};

#define COW_UUID_SIZE 16
#define COW_BLOCK_LOG_SIZE 12
#define COW_BLOCK_SIZE (1 << COW_BLOCK_LOG_SIZE)
#define COW_HEADER_SIZE 4096
#define COW_MAGIC ((uint32_t)4776)
#define COW_CLEAN 0
#define COW_INDEX_ONLY 1
#define COW_VMALLOC_UPPER 2

#define COW_VERSION_0 0
#define COW_VERSION_CHANGED_BLOCKS 1

/**
 * struct cow_header - Encapsulates the values stored at the beginning of the
 * COW file.
 */
struct cow_header {
        uint32_t magic; // COW header magic
        uint32_t flags; // COW file flags
        uint64_t fpos; // current file offset
        uint64_t fsize; // file size
        uint64_t seqid; // seqential id of snapshot (starts at 1)
        uint8_t uuid[COW_UUID_SIZE]; // uuid for this series of snapshots
        uint64_t version; // version of cow file format
        uint64_t nr_changed_blocks; // number of changed blocks since last
                                    // snapshot
};

struct dattobd_info {
        unsigned int minor;
        unsigned long state;
        int error;
        unsigned long cache_size;
        unsigned long long falloc_size;
        unsigned long long seqid;
        char uuid[COW_UUID_SIZE];
        char cow[PATH_MAX];
        char bdev[PATH_MAX];
        unsigned long long version;
        unsigned long long nr_changed_blocks;
};

struct dattobd_cow_dev_info {
        unsigned int minor; // in: minor of the device
        char cow_dev[PATH_MAX]; // block device holding the cow file, empty
                                // when it is the device being snapshot
        char cow[PATH_MAX]; // absolute path of the cow file on cow_dev,
                            // empty when cow_dev is empty
};

#define IOCTL_SETUP_SNAP                                                       \
        _IOW(DATTO_IOCTL_MAGIC, 1, struct setup_params) // in: see above
#define IOCTL_RELOAD_SNAP                                                      \
        _IOW(DATTO_IOCTL_MAGIC, 2, struct reload_params) // in: see above
#define IOCTL_RELOAD_INC                                                       \
        _IOW(DATTO_IOCTL_MAGIC, 3, struct reload_params) // in: see above
#define IOCTL_DESTROY _IOW(DATTO_IOCTL_MAGIC, 4, unsigned int) // in: minor
#define IOCTL_TRANSITION_INC                                                   \
        _IOW(DATTO_IOCTL_MAGIC, 5, unsigned int) // in: minor
#define IOCTL_TRANSITION_SNAP                                                  \
        _IOW(DATTO_IOCTL_MAGIC, 6, struct transition_snap_params) // in: see
                                                                  // above
#define IOCTL_RECONFIGURE                                                      \
        _IOW(DATTO_IOCTL_MAGIC, 7, struct reconfigure_params) // in: see above
#define IOCTL_DATTOBD_INFO                                                     \
        _IOR(DATTO_IOCTL_MAGIC, 8, struct dattobd_info) // in: see above
#define IOCTL_GET_FREE _IOR(DATTO_IOCTL_MAGIC, 9, int)
#define IOCTL_EXPAND_COW_FILE                                                  \
        _IOW(DATTO_IOCTL_MAGIC, 10, struct expand_cow_file_params) // in: see above
#define IOCTL_RECONFIGURE_AUTO_EXPAND                                          \
        _IOW(DATTO_IOCTL_MAGIC, 11, struct reconfigure_auto_expand_params) 
                                                              // in: see above

/*
 * Variants of setup / reload / transition to snapshot that take an optional
 * block device holding the cow file, and the matching info call. The ioctls
 * 1-11 above keep their numbers and structs.
 */
#define IOCTL_SETUP_SNAP_COW_DEV                                               \
        _IOW(DATTO_IOCTL_MAGIC, 12, struct setup_cow_dev_params) // in: see above
#define IOCTL_RELOAD_SNAP_COW_DEV                                              \
        _IOW(DATTO_IOCTL_MAGIC, 13, struct reload_cow_dev_params) // in: see above
#define IOCTL_RELOAD_INC_COW_DEV                                               \
        _IOW(DATTO_IOCTL_MAGIC, 14, struct reload_cow_dev_params) // in: see above
#define IOCTL_TRANSITION_SNAP_COW_DEV                                          \
        _IOW(DATTO_IOCTL_MAGIC, 15, struct transition_snap_cow_dev_params) // in:
                                                                  // see above
#define IOCTL_COW_DEV_INFO                                                     \
        _IOR(DATTO_IOCTL_MAGIC, 16, struct dattobd_cow_dev_info) // in: see above

#endif /* DATTOBD_H_ */
