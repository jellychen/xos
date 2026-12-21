/**
 * @file types.h
 * @brief Public POSIX scalar types for the native MiniOS runtime.
 */

#ifndef MINIOS_USER_SYS_TYPES_H
#define MINIOS_USER_SYS_TYPES_H

#include <stddef.h>

typedef unsigned int  id_t;
typedef int           pid_t;
typedef long          ssize_t;
typedef long          off_t;
typedef unsigned long pthread_t;
typedef unsigned int  socklen_t;
typedef unsigned int  mode_t;
typedef unsigned int  nlink_t;
typedef unsigned int  uid_t;
typedef unsigned int  gid_t;
typedef unsigned long ino_t;
typedef unsigned long dev_t;
typedef long          blksize_t;
typedef long          blkcnt_t;

#endif
