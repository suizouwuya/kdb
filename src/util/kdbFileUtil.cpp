/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbFileUtil.h"
#include <blogger.h>
#include <boost/filesystem.hpp>
#include <defer.h>
#include <kdbFormat.h>
#include <fstream>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>


namespace fs = boost::filesystem;


blog* kdbFileUtil::_log = blogger::getinstance();
blog* kdbFile::_log = blogger::getinstance();


kdbFileUtil::kdbFileUtil()
{
}

kdbFileUtil::~kdbFileUtil()
{
}

bool kdbFileUtil::makeSureFile(const std::string &filepath)
{
    if (fs::exists(filepath) && fs::is_regular_file(filepath))
        return true;

    // auto create dir
    auto dir = fs::path(filepath).parent_path();
    if (!fs::exists(dir) && !makeSureDir(dir.string()))
        return false;

    try {
        blogDebug(_log, "create file,path=%s", filepath.c_str());
        // 使用二进制模式创建文件
        std::ofstream file(filepath, std::ios::binary);
        if (!file)
        {
            std::error_code ec = std::error_code(errno, std::system_category());
            blogError(_log, "create file failed,path=%s,error=%s",
                      filepath.c_str(), ec.message().c_str());
            return false;
        }
        file.close();

        // 设置文件权限
        fs::permissions(filepath, fs::perms::owner_read | fs::perms::owner_write);
    } catch (const fs::filesystem_error& e) {
        // 权限设置失败，删除已创建的文件
        fsremove(filepath);
        return false;
    }

    return true;
}

bool kdbFileUtil::makeSureDir(const std::string &dirpath)
{
    if (fs::exists(dirpath) && fs::is_directory(dirpath))
        return true;

    auto parent = fs::path(dirpath).parent_path().string();
    if (!(parent == "" || parent == dirpath))
    {
        if (!makeSureDir(parent))
            return false;
    }

    try {
        blogInfo(_log, "create directory,dirpath=%s", dirpath.c_str());

        boost::system::error_code ec;
        if (!fs::create_directories(dirpath, ec))
        {
            blogError(_log, "create directory failed,dir=%s,error=%s", dirpath.c_str(), ec.message().c_str());
            return false;
        }
        if (ec)
        {
            blogError(_log, "create directory failed,dir=%s,error=%s", dirpath.c_str(), ec.message().c_str());
            return false;
        }

        // 设置目录权限
        fs::permissions(dirpath, fs::perms::owner_all, ec);
        if (ec)
        {
            blogError(_log, "set permission owner_all failed,dir=%s,error=%s", dirpath.c_str(), ec.message().c_str());
            fs::remove_all(dirpath, ec);
            if (ec)
            {
                blogError(_log, "remove all failed,dir=%s,error=%s", dirpath.c_str(), ec.message().c_str());
            }
            return false;
        }

        if (!fsyncPath(dirpath))
            return false;
    } catch (const fs::filesystem_error& e) {
        blogError(_log, "create directory failed,dir=%s,error=%s", dirpath.c_str(), e.what());

        // 权限设置失败，删除已创建的目录
        boost::system::error_code ec;
        fs::remove_all(dirpath, ec);
        if (ec)
        {
            blogError(_log, "remove all failed,dir=%s,error=%s", dirpath.c_str(), ec.message().c_str());
        }
        return false;
    }

    return true;
}

bool kdbFileUtil::fsyncPath(const std::string& path)
{
    int fd = open(path.c_str(), O_RDONLY);
    if (fd == -1)
    {
        std::error_code ec = std::error_code(errno, std::system_category());
        blogError(_log, "Failed to open path,path=%s,error=%s", path.c_str(), ec.message().c_str());
        return false;
    }
    defer {
        close(fd);
    };

    if (fsync(fd) != 0)
    {
        std::error_code ec = std::error_code(errno, std::system_category());
        blogError(_log, "Failed to sync path to disk,path=%s,error=%s", path.c_str(), ec.message().c_str());
        return false;
    }
    return true;
}

int64 kdbFileUtil::fsFilesize(const std::string &path)
{
    boost::system::error_code ec;
    auto filesize = fs::file_size(path, ec);
    if (ec)
    {
        blogError(_log, "get file size failed,path=%s,error=%s", path.c_str(), ec.message().c_str());
        return -1;
    }
    return filesize;
}

int64 kdbFileUtil::fsFilesize(int fd, const std::string &path)
{
    struct stat st;
    if (fstat(fd, &st) == -1)
    {
        std::error_code ec = std::error_code(errno, std::system_category());
        blogError(_log, "get file size failed,path=%s,error=%s", path.c_str(), ec.message().c_str());
        return -1;
    }
    return st.st_size;
}

bool kdbFileUtil::fsrename(const std::string &from, const string &to)
{
    blogDebug(_log, "rename file,from=%s,to=%s", from.c_str(), to.c_str());
    boost::system::error_code ec;
    fs::rename(from, to, ec);
    if (ec)
    {
        blogError(_log, "rename file failed,from=%s,to=%s,error=%s", from.c_str(), to.c_str(), ec.message().c_str());
        return false;
    }
    return true;
}

bool kdbFileUtil::fsexist(const std::string &path)
{
    return fs::exists(path);
}

bool kdbFileUtil::fsremove(const std::string &from)
{
    blogDebug(_log, "remove file,path=%s", from.c_str());
    boost::system::error_code ec;
    fs::remove(from, ec);
    if (ec)
    {
        blogError(_log, "remove file failed,path=%s,error=%s", from.c_str(), ec.message().c_str());
        return false;
    }
    return true;
}

string kdbFileUtil::toAbsolutePath(const string &path)
{
    fs::path p(path);
    return fs::absolute(p).string();
}

string kdbFileUtil::resolveRelativePath(const string &basePath, const string &path)
{
    fs::path p(path);
    if (p.is_absolute())
        return p.string();
    fs::path base(basePath);
    fs::path dir = base.has_parent_path() ? base.parent_path() : fs::current_path();
    return fs::absolute(dir / p).string();
}

string kdbFileUtil::executablePath()
{
    char buf[4096];
    ssize_t len = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len <= 0)
        return string();
    buf[len] = '\0';
    return fs::absolute(fs::path(buf)).string();
}

string kdbFileUtil::configBesideExecutable(const string &name)
{
    string exe = executablePath();
    if (exe.empty())
        return string();
    fs::path p(exe);
    if (!p.has_parent_path())
        return string();
    return fs::absolute(p.parent_path() / name).string();
}

int kdbFileUtil::lockFile(const string &path)
{
    if (!makeSureFile(path))
        return -1;
    // 打开文件（不存在则创建）
    int fd = ::open(path.c_str(), O_RDWR | O_CREAT, 0600);
    if (fd == -1)
    {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "open lock file failed,path=%s,error=%s(%d)",
                  path.c_str(), ec.message().c_str(), ec.value());
        return -1;
    }

    // 设置非阻塞写锁（独占锁）
    struct flock lock = {
        .l_type = F_WRLCK,     // 写锁（独占）
        .l_whence = SEEK_SET,  // 从文件头开始
        .l_start = 0,          // 偏移0
        .l_len = 0             // 锁定整个文件
    };

    // 非阻塞方式尝试获取锁
    if (fcntl(fd, F_SETLK, &lock) == -1) {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "lock file failed,path=%s,error=%s(%d)",
                  path.c_str(), ec.message().c_str(), ec.value());

        ::close(fd);  // 获取失败立即关闭文件
        return -1;
    }

    return fd;
}
/**
 * @brief 检查指定文件是否已被上锁（通常是写锁/独占锁）。
 * @param path 要检查的文件路径。
 * @return true 文件已被其他进程上锁；false 文件未被上锁或检查过程中发生错误（错误会记录日志）。
 */
kdbReturnBool kdbFileUtil::isFileLocked(const std::string &path)
{
    if (!fsexist(path))
        return false;
    // 1. 以只读方式打开文件，避免影响文件内容。
    int fd = ::open(path.c_str(), O_RDONLY);
    if (fd == -1) {
        std::error_code ec(errno, std::system_category());
        // 如果文件不存在，通常意味着没有锁，但这里选择记录错误并返回true（保守起见，视为不可用）
        blogError(_log, "open file for lock check failed, path=%s, error=%s(%d)",
                 path.c_str(), ec.message().c_str(), ec.value());
        return true; // 无法打开文件，保守返回已锁定
    }
    defer {
        ::close(fd);
    };

    // 2. 设置要检查的锁类型（这里主要关心写锁/独占锁）
    struct flock lock = {
        .l_type = F_WRLCK,   // 检查是否存在写锁（独占锁）
        .l_whence = SEEK_SET,
        .l_start = 0,
        .l_len = 0          // 检查整个文件
    };

    // 3. 使用 F_GETLK 命令查询锁信息。
    //    如果存在会阻止我们上面描述的锁（F_WRLCK）的锁，则fcntl会将lock结构体中的信息覆盖为那个锁的详细信息。
    if (fcntl(fd, F_GETLK, &lock) == -1) {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "check file lock failed, path=%s, error=%s(%d)",
                 path.c_str(), ec.message().c_str(), ec.value());
        return true; // 检查失败，保守返回已锁定
    }

    // 4. 根据查询结果判断
    //    - 如果 l_type 被设置为 F_UNLCK，说明文件区域未被锁定。
    //    - 否则，说明存在其他锁（通常是另一个进程持有的写锁）。
    return (lock.l_type != F_UNLCK);
}

void kdbFileUtil::unlockFile(int fd)
{
    if (fd >= 0)
        ::close(fd);
}



kdbFile::kdbFile(int fd, const string& path)
{
    _fd = fd;
    _path = path;
    _hasError = false;
}

kdbFile::~kdbFile()
{
    if (_fd != -1)
    {
        ::close(_fd);
        _fd = -1;
    }
}

/**
 * @param path
 * @param openflags O_CREAT|O_TRUNC|O_WRONLY  O_RDONLY O_RDWR
 * @return
 */
std::shared_ptr<kdbFile> kdbFile::Open(const std::string &path, int openflags)
{
    blogDebug(_log, "open file,path=%s,flags=%d", path.c_str(), openflags);

    std::shared_ptr<kdbFile> ptr;

    int fd = ::open(path.c_str(), openflags, 0600);
    if (fd == -1)
    {
        std::error_code ec = std::error_code(errno, std::system_category());
        blogError(_log, "Failed to open file,path=%s,error=%s", path.c_str(), ec.message().c_str());
        return ptr;
    }
    ptr = std::shared_ptr<kdbFile>(new kdbFile(fd, path));
    return ptr;
}

bool kdbFile::write(const char* buf, uint size)
{
    blogTrace(_log, "file write,path=%s,size=%d", _path.c_str(), size);
    auto written = ::write(_fd, buf, size);
    if (written != size)
    {
        std::error_code ec = std::error_code(errno, std::system_category());
        blogError(_log, "Failed to write file,path=%s, expected=%u,written=%zu, error=%s",
                  _path.c_str(), size, written, ec.message().c_str());
        _hasError = true;
        return false;
    }
    return true;
}

bool kdbFile::write(const string &str)
{
    return write(str.data(), str.size());
}

bool kdbFile::writeLines(const std::vector<string> &vecLine)
{
    for (auto& line : vecLine)
    {
        if (!write(line.data(), line.size()))
            return false;
        if (!write("\n", 1))
            return false;
    }
    return true;
}

bool kdbFile::sync()
{
    blogTrace(_log, "file sync,path=%s", _path.c_str());
    if (fsync(_fd) != 0)
    {
        std::error_code ec = std::error_code(errno, std::system_category());
        blogError(_log, "Failed to sync file to disk,path=%s, error=%s",
                  _path.c_str(), ec.message().c_str());
        _hasError = true;
        return false;
    }
    return true;
}

/**
 * @param whence    SEEK_SET(开始) SEEK_CUR(当前) SEEK_END(结尾)
 * @param offset    移动的数量，可以<0或>0
 * @return
 */
bool kdbFile::seek(int whence, off_t offset)
{
    if (whence == SEEK_CUR && offset == 0)
        return true;

    if (lseek(_fd, offset, whence) < 0)
    {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "seek file failed,path=%s,seek=(%d:%ld),error=%s(%d)",
                  _path.c_str(), whence, offset, ec.message().c_str(), ec.value());
        _hasError = true;
        return false;
    }
    return true;
}

/**
 * @param buf
 * @param size  buf size && max read size
 * @return  <0:error
 *          ==0:eof
 *          >0:success
 */
int64 kdbFile::read(char *buf, uint size)
{
    auto rsize = ::read(_fd, buf, size);
    if (rsize < 0 || rsize > size)
    {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "read file failed,path=%s,readsize=%d,readsize=%ld,error=%s",
                  _path.c_str(), size, rsize, ec.message().c_str());
        _hasError = true;
        return false;
    }
    return rsize;
}

uint64 kdbFile::totalSize()
{
    struct stat st;
    if (fstat(_fd, &st) == 0)
        return st.st_size;

    _hasError = true;
    std::error_code ec(errno, std::system_category());
    blogError(_log, "read file fstat failed,path=%s,error=%s",
              _path.c_str(), ec.message().c_str());
    return 0;
}

uint64 kdbFile::remainSize()
{
    int64_t rsize = readSize();
    int64_t tsize = totalSize();
    if (tsize < rsize)
    {
        blogError(_log, "get remain size failed, total size(%ld) > read size(%ld),path=%s",
                  tsize, rsize, _path.c_str());
        return 0;
    }
    return tsize - rsize;
}

uint64 kdbFile::readSize()
{
    off_t pos = lseek(_fd, 0, SEEK_CUR);
    if (pos < 0)
    {
        _hasError = true;
        std::error_code ec(errno, std::system_category());
        blogError(_log, "lseek when get read size failed,path=%s,error=%s",
                  _path.c_str(), ec.message().c_str());
        return 0;
    }
    return pos;
}

bool kdbFile::checkError()
{
    auto hasError = _hasError;
    _hasError = false;
    return hasError;
}
