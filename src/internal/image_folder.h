#ifndef QUIREWISE_IMAGE_INTERNAL_IMAGE_FOLDER_H
#define QUIREWISE_IMAGE_INTERNAL_IMAGE_FOLDER_H

/*
 * Private Quirewise::Image header.  Not installed and not part of the public
 * contract: external consumers must use quirewise/image/image.h and
 * quirewise/image/pixels.h instead of including this file.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define QUIREWISE_IMAGE_IMAGE_FOLDER_ABI_VERSION 1u

#define QWIMAGE_FOLDER_DEFAULT_MAX_ENTRIES 10000u
#define QWIMAGE_FOLDER_DEFAULT_MAX_TOTAL_BYTES UINT64_C(1073741824)
#define QWIMAGE_FOLDER_DEFAULT_MAX_FILE_BYTES UINT64_C(268435456)

typedef enum QwImageFolderStatus {
    QWIMAGE_FOLDER_OK = 0,
    QWIMAGE_FOLDER_INVALID_ARGUMENT = -1,
    QWIMAGE_FOLDER_OUT_OF_MEMORY = -2,
    QWIMAGE_FOLDER_IO_ERROR = -3,
    QWIMAGE_FOLDER_EMPTY = -4,
    QWIMAGE_FOLDER_RESOURCE_LIMIT = -5
} QwImageFolderStatus;

typedef struct QwImageFileEntry {
    /* UTF-8 full path owned by QwImageFolder and released with its free function. */
    char *path;
    uint64_t file_size;
} QwImageFileEntry;

typedef struct QwImageFolderOptions {
    /* A zero limit selects the documented default. */
    size_t max_entries;
    uint64_t max_total_bytes;
    uint64_t max_single_file_bytes;
} QwImageFolderOptions;

typedef struct QwImageFolder {
    QwImageFileEntry *entries;
    size_t count;
    uint64_t total_bytes;
} QwImageFolder;

/*! Return the ABI version compiled into the installed image package. */
uint32_t qwimage_folder_abi_version(void);
/*! Return 1 when the path names a readable directory. */
int qwimage_folder_is_directory(const char *path);

/* Pass a zero-initialized output value. Lists supported raster-image names and Lists supported raster-image names in natural filename order. The directory is not traversed
 * recursively. Windows paths are UTF-8; POSIX paths retain native path bytes. */
QwImageFolderStatus qwimage_folder_open(const char *path,
                                         const QwImageFolderOptions *options,
                                         QwImageFolder *out_folder);
/*! Release a document returned by the parser; NULL is accepted. */
void qwimage_folder_free(QwImageFolder *folder);
/*! Return a static human-readable name for a status code. */
const char *qwimage_folder_status_string(QwImageFolderStatus status);

#ifdef __cplusplus
}
#endif

#endif
