/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBFILEUTIL_H_
#define KDB_UTIL_KDBFILEUTIL_H_

#include <fcntl.h>

#include <kdbprec.h>
#include <blog.h>
#include <kdbValue.h>

class kdbFileUtil
{
    kdbFileUtil();
    virtual ~kdbFileUtil();
public:
    static bool fsexist(const std::string& path);

    static bool makeSureFile(const std::string& filepath);
    static bool makeSureDir(const std::string& dirpath);
    static bool fsyncPath(const std::string& path);

    // @return  <0:error
    //          >=0 : success
    static int64 fsFilesize(const std::string& path);
    // @param   path    仅作为日志打印用途
    static int64 fsFilesize(int fd, const std::string& path);
    static bool fsrename(const std::string& from, const string& to);
    static bool fsremove(const std::string& from);

    static string toAbsolutePath(const string& path);
    /* Resolve path relative to the directory containing basePath (typically kdb.config). */
    static string resolveRelativePath(const string& basePath, const string& path);
    static string executablePath();
    static string configBesideExecutable(const string& name = "kdb.config");

    // @return  fd  -1:error
    //              >0:success
    // @see ::close(@return) or unlockFile
    static int lockFile(const string& path);

    /**
     * @brief 检查指定文件是否已被上锁（通常是写锁/独占锁）。
     * @param path 要检查的文件路径。
     * @return true 文件已被其他进程上锁；false 文件未被上锁或检查过程中发生错误（错误会记录日志）。
     */
    static kdbReturnBool isFileLocked(const std::string &path);
    static void unlockFile(int fd);

private:
    static blog*    _log;
};

class kdbFile
{
    kdbFile(int fd, const string& path);
public:
    ~kdbFile();
public:
    /**
     * @param path
     * @param openflags O_CREAT|O_TRUNC|O_WRONLY  O_RDONLY O_RDWR
     * @return
     */
    static std::shared_ptr<kdbFile> Open(const std::string& path, int openflags);

public:
    /**
     * @param whence    SEEK_SET(开始) SEEK_CUR(当前) SEEK_END(结尾)
     * @param offset    移动的数量，可以<0或>0
     * @return
     */
    bool seek(int whence, off_t offset);

    bool write(const char* buf, uint size);
    bool write(const string& str);
    bool writeLines(const std::vector<string>& vecLine);
    // 必须手动sync，否则不会自动sync
    bool sync();

    /**
     * @param buf
     * @param size  buf size && max read size
     * @return  <0:error
     *          ==0:eof
     *          >0:success
     */
    int64 read(char* buf, uint size);
    // 总大小
    uint64 totalSize();
    // 剩余可读大小
    uint64 remainSize();
    // 已读大小
    uint64 readSize();

    // check && reset error
    // @return  true: has error
    //          false: no error
    bool checkError();
private:
    static blog*    _log;
    int _fd;
    string  _path;
    bool    _hasError;
};

#endif /* KDB_UTIL_KDBFILEUTIL_H_ */
