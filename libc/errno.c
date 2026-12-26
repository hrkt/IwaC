/* errno.c -- エラー番号と strerror
 * (設計は doc/libc.md)
 */
#include <errno.h>

int errno;

char *strerror(int errnum) {
    if (errnum == EPERM)
        return "Operation not permitted";
    if (errnum == ENOENT)
        return "No such file or directory";
    if (errnum == ESRCH)
        return "No such process";
    if (errnum == EINTR)
        return "Interrupted system call";
    if (errnum == EIO)
        return "Input/output error";
    if (errnum == EAGAIN)
        return "Resource temporarily unavailable";
    if (errnum == EBADF)
        return "Bad file descriptor";
    if (errnum == ENOMEM)
        return "Cannot allocate memory";
    if (errnum == EACCES)
        return "Permission denied";
    if (errnum == EEXIST)
        return "File exists";
    if (errnum == ENOTDIR)
        return "Not a directory";
    if (errnum == EISDIR)
        return "Is a directory";
    if (errnum == EINVAL)
        return "Invalid argument";
    if (errnum == ENOSPC)
        return "No space left on device";
    if (errnum == EROFS)
        return "Read-only file system";
    if (errnum == EDEADLK)
        return "Resource deadlock avoided";
    if (errnum == EXDEV)
        return "Cross-device link";
    if (errnum == ENOTEMPTY)
        return "Directory not empty";
    if (errnum == ELOOP)
        return "Too many levels of symbolic links";
    if (errnum == ENAMETOOLONG)
        return "File name too long";
    if (errnum == EOPNOTSUPP)
        return "Operation not supported";
    if (errnum == EILSEQ)
        return "Invalid or incomplete multibyte or wide character";
    if (errnum == EFTYPE)
        return "Inappropriate file type or format";
    if (errnum == ENOSYS)
        return "Function not implemented";
    return "Unknown error";
}
