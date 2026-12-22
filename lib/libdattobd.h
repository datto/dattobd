/* SPDX-License-Identifier: LGPL-2.1-or-later */

/*
 * Copyright (C) 2015 Datto Inc.
 */

#ifndef LIBDATTOBD_H_
#define LIBDATTOBD_H_

#include "dattobd.h"

#ifdef __cplusplus
extern "C" {
#endif

int dattobd_setup_snapshot(unsigned int minor, char *bdev, char *cow, unsigned long fallocated_space, unsigned long cache_size);

int dattobd_reload_snapshot(unsigned int minor, char *bdev, char *cow, unsigned long cache_size);

int dattobd_reload_incremental(unsigned int minor, char *bdev, char *cow, unsigned long cache_size);

int dattobd_destroy(unsigned int minor);

int dattobd_transition_incremental(unsigned int minor);

int dattobd_transition_snapshot(unsigned int minor, char *cow, unsigned long fallocated_space);

int dattobd_reconfigure(unsigned int minor, unsigned long cache_size);

int dattobd_info(unsigned int minor, struct dattobd_info *info);

int dattobd_expand_cow_file(unsigned int minor, uint64_t size);

int dattobd_reconfigure_auto_expand(unsigned int minor, uint64_t step_size, uint64_t reserved_space);

/*
 * Variants that take an optional block device holding the cow file. A NULL
 * cow_dev means the cow file is on the block device being snapshot (the
 * default, same as the functions above). Otherwise cow is an absolute path to
 * a file on cow_dev, which must be another block device than bdev.
 */
int dattobd_setup_snapshot_cow_dev(unsigned int minor, char *bdev, char *cow, char *cow_dev, unsigned long fallocated_space, unsigned long cache_size);

int dattobd_reload_snapshot_cow_dev(unsigned int minor, char *bdev, char *cow, char *cow_dev, unsigned long cache_size);

int dattobd_reload_incremental_cow_dev(unsigned int minor, char *bdev, char *cow, char *cow_dev, unsigned long cache_size);

int dattobd_transition_snapshot_cow_dev(unsigned int minor, char *cow, char *cow_dev, unsigned long fallocated_space);

/**
 * Get the block device holding the cow file. info->cow_dev and info->cow are
 * empty strings when the cow file is on the block device being snapshot.
 */
int dattobd_cow_dev_info(unsigned int minor, struct dattobd_cow_dev_info *info);

/**
 * Get the first available minor.
 *
 * @returns non-negative number if minor is available, otherwise -1
 */
int dattobd_get_free_minor(void);

#ifdef __cplusplus
}
#endif

#endif /* LIBDATTOBD_H_ */
