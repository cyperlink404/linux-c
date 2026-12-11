#ifndef CFS_H
#define CFS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) && defined(CFS_SHARED)
#  if defined(CFS_BUILD)
#    define CFS_API __declspec(dllexport)
#  else
#    define CFS_API __declspec(dllimport)
#  endif
#else
#  define CFS_API
#endif

typedef enum cfs_status {
    CFS_OK = 0,
    CFS_END = 1,
    CFS_ERR_INVALID_ARGUMENT = 2,
    CFS_ERR_NOT_FOUND = 3,
    CFS_ERR_ALREADY_EXISTS = 4,
    CFS_ERR_ACCESS_DENIED = 5,
    CFS_ERR_NOT_A_DIRECTORY = 6,
    CFS_ERR_IS_A_DIRECTORY = 7,
    CFS_ERR_NOT_EMPTY = 8,
    CFS_ERR_NO_SPACE = 9,
    CFS_ERR_NAME_TOO_LONG = 10,
    CFS_ERR_INVALID_PATH = 11,
    CFS_ERR_IO = 12,
    CFS_ERR_NO_MEMORY = 13,
    CFS_ERR_UNSUPPORTED = 14
} cfs_status;

typedef enum cfs_file_type {
    CFS_TYPE_UNKNOWN = 0,
    CFS_TYPE_FILE = 1,
    CFS_TYPE_DIR = 2,
    CFS_TYPE_SYMLINK = 3,
    CFS_TYPE_OTHER = 4
} cfs_file_type;

typedef struct cfs_stat {
    cfs_file_type type;
    uint64_t size;
    uint32_t mode;
    int64_t mtime_ns;
} cfs_stat;

typedef struct cfs_buffer {
    uint8_t *data;
    size_t len;
    size_t cap;
} cfs_buffer;

typedef struct cfs_dirent {
    /* Valid until the next cfs_dir_next() or cfs_dir_close(). */
    const char *name;
    cfs_file_type type;
} cfs_dirent;

typedef struct cfs_dir cfs_dir;

/* Optional: called automatically on first use if omitted. */
CFS_API cfs_status cfs_init(void);
CFS_API void cfs_deinit(void);

CFS_API const char *cfs_last_error(void);
CFS_API const char *cfs_strerror(cfs_status status);

CFS_API cfs_status cfs_stat_path(const char *path, cfs_stat *out);
CFS_API cfs_status cfs_exists(const char *path, int *out);

CFS_API cfs_status cfs_read_file(const char *path, cfs_buffer *out);
CFS_API cfs_status cfs_write_file(const char *path, const void *data, size_t len);
CFS_API cfs_status cfs_append_file(const char *path, const void *data, size_t len);

CFS_API cfs_status cfs_copy_file(const char *src, const char *dst, int overwrite);
CFS_API cfs_status cfs_rename(const char *old_path, const char *new_path);
CFS_API cfs_status cfs_remove(const char *path);
CFS_API cfs_status cfs_remove_all(const char *path);

CFS_API cfs_status cfs_create_dir(const char *path);
CFS_API cfs_status cfs_create_dirs(const char *path);

CFS_API cfs_status cfs_dir_open(const char *path, cfs_dir **out);
CFS_API cfs_status cfs_dir_next(cfs_dir *dir, cfs_dirent *out);
CFS_API void cfs_dir_close(cfs_dir *dir);

CFS_API void cfs_buffer_free(cfs_buffer *buffer);
CFS_API cfs_status cfs_path_join(const char *a, const char *b, cfs_buffer *out);

#ifdef __cplusplus
}
#endif

#endif
