/// @file  syscalls.c
/// @brief 裸机 newlib 系统调用桩。
#include <errno.h>

/// @brief close 系统调用的裸机弱符号桩。
/// @param file [in] 文件描述符。
/// @return 始终返回 -1。
__attribute__((weak)) int _close(int file)
{
    (void)file;
    errno = ENOSYS;
    return -1;
}

/// @brief lseek 系统调用的裸机弱符号桩。
/// @param file [in] 文件描述符。
/// @param ptr [in] 偏移量。
/// @param dir [in] 寻址基准。
/// @return 始终返回 -1。
__attribute__((weak)) int _lseek(int file, int ptr, int dir)
{
    (void)file;
    (void)ptr;
    (void)dir;
    errno = ENOSYS;
    return -1;
}

/// @brief read 系统调用的裸机弱符号桩。
/// @param file [in] 文件描述符。
/// @param data [out] 输出缓冲区；该桩不会修改它。
/// @param size [in] 请求的字节数。
/// @return 始终返回 -1。
__attribute__((weak)) int _read(int file, char *data, int size)
{
    (void)file;
    (void)data;
    (void)size;
    errno = ENOSYS;
    return -1;
}

/// @brief write 系统调用的裸机弱符号桩。
/// @param file [in] 文件描述符。
/// @param data [in] 输入缓冲区；仅在本次调用期间借用。
/// @param size [in] 输入字节数。
/// @return 始终返回 -1。
__attribute__((weak)) int _write(int file, char *data, int size)
{
    (void)file;
    (void)data;
    (void)size;
    errno = ENOSYS;
    return -1;
}
