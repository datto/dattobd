// SPDX-License-Identifier: GPL-2.0-only

/*
 * Copyright (C) 2015 Datto Inc.
 */

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <ctype.h>

#include "libdattobd.h"

static void print_help(int status){
	printf("Usage:\n");
	printf("\tdbdctl setup-snapshot [-c <cache size>] [-f fallocate] [-d <cow device>] <block device> <cow file> <minor>\n");
	printf("\tdbdctl reload-snapshot [-c <cache size>] [-d <cow device>] <block device> <cow file> <minor>\n");
	printf("\tdbdctl reload-incremental [-c <cache size>] [-d <cow device>] <block device> <cow file> <minor>\n");
	printf("\tdbdctl destroy <minor>\n");
	printf("\tdbdctl transition-to-incremental <minor>\n");
	printf("\tdbdctl transition-to-snapshot [-f fallocate] [-d <cow device>] <cow file> <minor>\n");
	printf("\tdbdctl reconfigure [-c <cache size>] <minor>\n");
	printf("\tdbdctl expand-cow-file <size> <minor>\n");
	printf("\tdbdctl reconfigure-auto-expand [-r <reserved space>] <step size> <minor>\n");
	printf("\tdbdctl help\n\n");
	printf("<cow file> should be specified as an absolute path.\n");
	printf("cache size should be provided in bytes, and fallocate should be provided in megabytes.\n");
	printf("in expand-cow-file and reconfigure-auto-expand size should be provided in megabytes.\n");
	printf("note: if the -c or -f options are not specified for any given call, module defaults are used.\n");
	printf("-d <cow device> is optional: the block device holding the cow file. It defaults to the block device being snapshot.\n");
	printf("with -d, the cow file must be on that other block device; give it as an absolute path also for reloads.\n");
	exit(status);
}

static int parse_ul(const char *str, unsigned long *out){
	long long tmp;
	const char *c = str;

	//check that string is an integer number and has a length
	do{
		if(!isdigit(*c)) goto error;
		c++;
	}while(*c);

	//convert to long long
	tmp = strtoll(str, NULL, 0);
	if(errno) goto error;

	//check boundaries
	if(tmp < 0 || tmp == LLONG_MAX){
		errno = ERANGE;
		goto error;
	}

	*out = (unsigned long)tmp;
	return 0;

error:
	*out = 0;
	return -1;
}

static int parse_ui(const char *str, unsigned int *out){
	long tmp;
	const char *c = str;

	//check that string is an integer number and has a length
	do{
		if(!isdigit(*c)) goto error;
		c++;
	}while(*c);

	//convert to long
	tmp = strtol(str, NULL, 0);
	if(errno) goto error;

	//check boundaries
	if(tmp < 0 || tmp == LONG_MAX){
		errno = ERANGE;
		goto error;
	}

	*out = (unsigned int)tmp;
	return 0;

error:
	*out = 0;
	return -1;
}

static int parse_ui64(const char *str, uint64_t *out){
	if(sizeof(unsigned long long) < sizeof(uint64_t)){
		errno = EINVAL;
		goto error;
	}
	
	unsigned long long tmp;
	const char *c = str;

	//check that string is an integer number and has a length
	do{
		if(!isdigit(*c)) goto error;
		c++;
	}while(*c);

	//convert to unsigned long long
	tmp = strtoull(str, NULL, 0);
	if(errno) goto error;

	*out = (uint64_t)tmp;
	return 0;

error:
	*out = 0;
	return -1;
}

static int handle_setup_snap(int argc, char **argv){
	int ret, c;
	unsigned int minor;
	unsigned long cache_size = 0, fallocated_space = 0;
	char *bdev, *cow, *cow_dev = NULL;

	//get cache size, fallocated space and cow device params, if given
	while((c = getopt(argc, argv, "c:f:d:")) != -1){
		switch(c){
		case 'c':
			ret = parse_ul(optarg, &cache_size);
			if(ret) goto error;
			break;
		case 'f':
			ret = parse_ul(optarg, &fallocated_space);
			if(ret) goto error;
			break;
		case 'd':
			cow_dev = optarg;
			break;
		default:
			errno = EINVAL;
			goto error;
		}
	}

	if(argc - optind != 3){
		errno = EINVAL;
		goto error;
	}

	bdev = argv[optind];
	cow = argv[optind + 1];

	ret = parse_ui(argv[optind + 2], &minor);
	if(ret) goto error;

	if(cow_dev) return dattobd_setup_snapshot_cow_dev(minor, bdev, cow, cow_dev, fallocated_space, cache_size);
	return dattobd_setup_snapshot(minor, bdev, cow, fallocated_space, cache_size);

error:
	perror("error interpreting setup snapshot parameters");
	print_help(-1);
	return 0;
}

static int handle_reload_snap(int argc, char **argv){
	int ret, c;
	unsigned int minor;
	unsigned long cache_size = 0;
	char *bdev, *cow, *cow_dev = NULL;

	//get cache size and cow device params, if given
	while((c = getopt(argc, argv, "c:d:")) != -1){
		switch(c){
		case 'c':
			ret = parse_ul(optarg, &cache_size);
			if(ret) goto error;
			break;
		case 'd':
			cow_dev = optarg;
			break;
		default:
			errno = EINVAL;
			goto error;
		}
	}

	if(argc - optind != 3){
		errno = EINVAL;
		goto error;
	}

	bdev = argv[optind];
	cow = argv[optind + 1];

	ret = parse_ui(argv[optind + 2], &minor);
	if(ret) goto error;

	if(cow_dev) return dattobd_reload_snapshot_cow_dev(minor, bdev, cow, cow_dev, cache_size);
	return dattobd_reload_snapshot(minor, bdev, cow, cache_size);

error:
	perror("error interpreting reload snapshot parameters");
	print_help(-1);
	return 0;
}

static int handle_reload_inc(int argc, char **argv){
	int ret, c;
	unsigned int minor;
	unsigned long cache_size = 0;
	char *bdev, *cow, *cow_dev = NULL;

	//get cache size and cow device params, if given
	while((c = getopt(argc, argv, "c:d:")) != -1){
		switch(c){
		case 'c':
			ret = parse_ul(optarg, &cache_size);
			if(ret) goto error;
			break;
		case 'd':
			cow_dev = optarg;
			break;
		default:
			errno = EINVAL;
			goto error;
		}
	}

	if(argc - optind != 3){
		errno = EINVAL;
		goto error;
	}

	bdev = argv[optind];
	cow = argv[optind + 1];

	ret = parse_ui(argv[optind + 2], &minor);
	if(ret) goto error;

	if(cow_dev) return dattobd_reload_incremental_cow_dev(minor, bdev, cow, cow_dev, cache_size);
	return dattobd_reload_incremental(minor, bdev, cow, cache_size);

error:
	perror("error interpreting reload incremental parameters");
	print_help(-1);
	return 0;
}

static int handle_destroy(int argc, char **argv){
	int ret;
	unsigned int minor;

	if(argc != 2){
		errno = EINVAL;
		goto error;
	}

	ret = parse_ui(argv[1], &minor);
	if(ret) goto error;

	return dattobd_destroy(minor);

error:
	perror("error interpreting destroy parameters");
	print_help(-1);
	return 0;
}

static int handle_transition_inc(int argc, char **argv){
	int ret;
	unsigned int minor;

	if(argc != 2){
		errno = EINVAL;
		goto error;
	}

	ret = parse_ui(argv[1], &minor);
	if(ret) goto error;

	return dattobd_transition_incremental(minor);

error:
	perror("error interpreting transition to incremental parameters");
	print_help(-1);
	return 0;
}

static int handle_transition_snap(int argc, char **argv){
	int ret, c;
	unsigned int minor;
	unsigned long fallocated_space = 0;
	char *cow, *cow_dev = NULL;

	//get fallocated space and cow device params, if given
	while((c = getopt(argc, argv, "f:d:")) != -1){
		switch(c){
		case 'f':
			ret = parse_ul(optarg, &fallocated_space);
			if(ret) goto error;
			break;
		case 'd':
			cow_dev = optarg;
			break;
		default:
			errno = EINVAL;
			goto error;
		}
	}

	if(argc - optind != 2){
		errno = EINVAL;
		goto error;
	}

	cow = argv[optind];

	ret = parse_ui(argv[optind + 1], &minor);
	if(ret) goto error;

	if(cow_dev) return dattobd_transition_snapshot_cow_dev(minor, cow, cow_dev, fallocated_space);
	return dattobd_transition_snapshot(minor, cow, fallocated_space);

error:
	perror("error interpreting transition to snapshot parameters");
	print_help(-1);
	return 0;
}

static int handle_reconfigure(int argc, char **argv){
	int ret, c;
	unsigned int minor;
	unsigned long cache_size = 0;

	//get cache size and fallocated space params, if given
	while((c = getopt(argc, argv, "c:")) != -1){
		switch(c){
		case 'c':
			ret = parse_ul(optarg, &cache_size);
			if(ret) goto error;
			break;
		default:
			errno = EINVAL;
			goto error;
		}
	}

	if(argc - optind != 1){
		errno = EINVAL;
		goto error;
	}

	ret = parse_ui(argv[optind], &minor);
	if(ret) goto error;

	return dattobd_reconfigure(minor, cache_size);

error:
	perror("error interpreting reconfigure parameters");
	print_help(-1);
	return 0;
}

static int handle_expand_cow_file(int argc, char **argv){
	int ret;
	unsigned int minor;
	uint64_t size;

	if(argc != 3){
		errno = EINVAL;
		goto error;
	}

	ret = parse_ui64(argv[1], &size);
	if(ret) goto error;

	ret = parse_ui(argv[2], &minor);
	if(ret) goto error;

	return dattobd_expand_cow_file(minor, size);

error:
	perror("error interpreting expand parameters");
	print_help(-1);
	return 0;
}

static int handle_reconfigure_auto_expand(int argc, char **argv){
	int ret, c;
	unsigned int minor;
	uint64_t step_size;
	uint64_t reserved_space = 0;

	//get cache size and fallocated space params, if given
	while((c = getopt(argc, argv, "r:")) != -1){
		switch(c){
		case 'r':
			ret = parse_ui64(optarg, &reserved_space);
			if(ret) goto error;
			break;
		default:
			errno = EINVAL;
			goto error;
		}
	}

	if(argc - optind != 2){
		errno = EINVAL;
		goto error;
	}

	ret = parse_ui64(argv[optind], &step_size);
	ret = parse_ui(argv[optind+1], &minor);
	if(ret) goto error;

	return dattobd_reconfigure_auto_expand(minor, step_size, reserved_space);

error:
	perror("error interpreting reconfigure auto expand parameters");
	print_help(-1);
	return 0;
}

int main(int argc, char **argv){
	int ret = 0;

	//check argc
	if(argc < 2) print_help(-1);

	if(access("/dev/datto-ctl", F_OK) != 0){
		errno = EINVAL;
		perror("driver does not appear to be loaded");
		return -1;
	}

	//route to appropriate handler or print help
	if(!strcmp(argv[1], "setup-snapshot")) ret = handle_setup_snap(argc - 1, argv + 1);
	else if(!strcmp(argv[1], "reload-snapshot")) ret = handle_reload_snap(argc - 1, argv + 1);
	else if(!strcmp(argv[1], "reload-incremental")) ret = handle_reload_inc(argc - 1, argv + 1);
	else if(!strcmp(argv[1], "destroy")) ret = handle_destroy(argc - 1, argv + 1);
	else if(!strcmp(argv[1], "transition-to-incremental")) ret = handle_transition_inc(argc - 1, argv + 1);
	else if(!strcmp(argv[1], "transition-to-snapshot")) ret = handle_transition_snap(argc - 1, argv + 1);
	else if(!strcmp(argv[1], "reconfigure")) ret = handle_reconfigure(argc - 1, argv + 1);
	else if(!strcmp(argv[1], "expand-cow-file")) ret = handle_expand_cow_file(argc - 1, argv + 1);
	else if(!strcmp(argv[1], "reconfigure-auto-expand")) ret = handle_reconfigure_auto_expand(argc - 1, argv + 1);
	else if(!strcmp(argv[1], "help")) print_help(0);
	else print_help(-1);

	if(ret) perror("driver returned an error performing specified action. check dmesg for more info");

	return ret;
}
