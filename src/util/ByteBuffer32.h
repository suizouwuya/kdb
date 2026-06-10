/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/

#ifndef _UTIL_BYTEBUFFER32_H_
#define _UTIL_BYTEBUFFER32_H_

#include <kdbprec.h>
#include <kdbCoding.h>

#include <assert.h>
#include <list>
#include <string>
#include <set>
#include <vector>
#include <memory>
#include <map>
#include <unordered_map>

#include <string.h>
#include <stdio.h>

#include <kdbSecureC.h>
#include <execinfo.h>


class ByteBufferException32 : public std::exception
{
public:
    ByteBufferException32( bool add, size_t pos, size_t sz, size_t esz )
    :add(add), pos(pos), size(sz), esize(esz)
    {
        char stack[10240];
        stack[0] = '\0';

        {
            const int maxStackSize = 10;
            void* stackptr[maxStackSize] = {NULL};
            int countStack = backtrace(stackptr, maxStackSize);
            do
            {
                if (countStack <= 1)
                    break;

                char** trace = backtrace_symbols(stackptr, countStack);
                if (trace == NULL)
                    break;
                int curStackSize = 0;
                for (int i=2; i<countStack; i++)
                {
                    int needSize = snprintf_s(stack+curStackSize, sizeof(stack)-curStackSize, sizeof(stack)-curStackSize, "[%d] %s ",
                                            i, trace[i]);
                    curStackSize += needSize;
                    if (curStackSize >= (int)sizeof(stack))
                    {
                        stack[sizeof(stack)-1] = '\0';
                        break;
                    }
                }
                free(trace);

            } while (0);
        }

        char str[10240];
        str[sizeof(str)-1] = '\0';
        sprintf_s(str, sizeof(str)-1, "Attempt %s in ByteBuffer (pos: %lu size: %lu) value with size: %lu,stack=[%s]",
                  (add ? "put" : "get"),
                pos, size, esize, stack);
        _what = str;
    }

    virtual const char* what() const throw()
    {
        return _what.c_str();
    }

protected:
    bool    add;
    size_t  pos;
    size_t  size;
    size_t  esize;
    string  _what;
};


class ByteBuffer32
{
public:
    const static size_t DEFAULT_SIZE = 64;

    // constructor
    ByteBuffer32(): _rpos(0), _wpos(0)
    {
        _storage.reserve(DEFAULT_SIZE);
    }
    // constructor
    ByteBuffer32(size_t res): _rpos(0), _wpos(0)
    {
        _storage.reserve(res);
    }
    // copy constructor
    ByteBuffer32(const ByteBuffer32 &buf): _rpos(buf._rpos), _wpos(buf._wpos), _storage(buf._storage) { }

    virtual ~ByteBuffer32()
    {
        clear();
    }

    void clear()
    {
        _storage.clear();
        _rpos = _wpos = 0;
    }
    void swap(ByteBuffer32& rhs)
    {
        _storage.swap(rhs._storage);
        std::swap(_rpos, rhs._rpos);
        std::swap(_wpos, rhs._wpos);
    }
    void swap(std::vector<uint8>& vdata)
    {
        clear();
        _storage.swap(vdata);
        _wpos += _storage.size();
    }
    // 回收内存：已读内存回收
    void recycle()
    {
        if (rpos() == 0 || wpos() == 0)
            return;
        if (rpos() >= wpos())
        {
            _wpos = _rpos = 0;
            _storage.clear();
            return;
        }
        size_t minErase = std::min(rpos(), wpos());
        _storage.erase(_storage.begin(), _storage.begin()+minErase);
        _wpos -= minErase;
        _rpos -= minErase;
    }
    bool operator==(const ByteBuffer32& other) const {
        return _storage == other._storage && _rpos == other._rpos && _wpos == other._wpos;
    }
    bool operator!=(const ByteBuffer32& other) const {
        return !(*this == other);
    }

    static uint32 readStringLen(const unsigned char* p)
    {
        uint32 value = 0;
        memcpy_s(&value, sizeof(value), p, sizeof(value));
        return DecodeFixed16((const unsigned char*)&value);
    }

    // 主动调用，不支持大小端解码
    template <typename T> void append(T value)
    {
        append((uint8 *)&value, sizeof(value));
    }
    template <typename T> void put(size_t pos,T value)
    {
        put(pos,(uint8 *)&value,sizeof(value));
    }

    static uint32 sizeOf(bool value) {
        return sizeof(char);
    }
    static uint32 sizeOf(const char* value) {
        return strlen(value)+1;
    }
    static uint32 sizeOf(const std::string& value) {
        return sizeof(uint32)+value.size();
    }
    static uint32 sizeOf(const ByteBuffer32& value) {
        // 与 operator<<(const ByteBuffer32&) 一致：长度前缀为 size_t 宽度，而非 uint32
        return sizeof(size_t)+value.size();
    }
    template <typename T>
    static uint32 sizeOf(const T& value) {
        static_assert(std::is_arithmetic<T>::value, "T must be arithmetic type");
        return sizeof(T);
    }
    static uint32 sizeOf() {
        return 0;
    }
    // 可变参数版本 - 递归计算所有参数大小之和
    template<typename T, typename ... Args>
    static uint32_t sizeOf(const T &first, const Args &... rest)
    {
        return sizeOf(first) + sizeOf(rest...);
    }

    ByteBuffer32& operator<<(bool value)
    {
        append<char>((char)value);
        return *this;
    }
    ByteBuffer32& operator<<(uint8 value)
    {
        append<uint8>(value);
        return *this;
    }
    ByteBuffer32& operator<<(uint16 value)
    {
        EncodeFixed16(_transformBuffer, value);
        append<uint16>(*(uint16*)_transformBuffer);
        return *this;
    }
    ByteBuffer32& operator<<(uint32 value)
    {
        EncodeFixed32(_transformBuffer, value);
        append<uint32>(*(uint32*)_transformBuffer);
        return *this;
    }
    ByteBuffer32& operator<<(uint64 value)
    {
        EncodeFixed64(_transformBuffer, value);
        append<uint64>(*(uint64*)_transformBuffer);
        return *this;
    }

    // signed as in 2e complement
    ByteBuffer32& operator<<(int8 value)
    {
        append<int8>(value);
        return *this;
    }
    ByteBuffer32& operator<<(int16 value)
    {
        EncodeFixed16(_transformBuffer, value);
        append<int16>(*(int16*)_transformBuffer);
        return *this;
    }
    ByteBuffer32& operator<<(int32 value)
    {
        EncodeFixed32(_transformBuffer, value);
        append<int32>(*(int32*)_transformBuffer);
        return *this;
    }
    ByteBuffer32& operator<<(int64 value)
    {
        EncodeFixed64(_transformBuffer, value);
        append<int64>(*(int64*)_transformBuffer);
        return *this;
    }

    // floating points
    ByteBuffer32& operator<<(float value)
    {
        append<float>(value);
        return *this;
    }
    ByteBuffer32& operator<<(double value)
    {
        append<double>(value);
        return *this;
    }
    template <typename T>
    ByteBuffer32& operator<<(T* value)
    {
        append<T*>(value);
        return *this;
    }
    ByteBuffer32& operator<<(const std::string &value)
    {
        operator<<((uint32)value.length());
        append((uint8 const *)value.c_str(), value.length());
        return *this;
    }
    ByteBuffer32& operator<<(const char *str)
    {
        append((uint8 const *)str, str ? strlen(str) : 0);
        append((uint8)0);
        return *this;
    }

    // append a byte buffer
    ByteBuffer32& operator<<(const ByteBuffer32& rhs)
    {
        operator<<((size_t)rhs.size());
        append( rhs.contents(), rhs.size() );
        return *this;
    }

    ByteBuffer32& operator>>(bool &value)
    {
        value = read<char>() > 0 ? true : false;
        return *this;
    }
    ByteBuffer32& operator>>(uint8 &value)
    {
        value = read<uint8>();
        return *this;
    }
    ByteBuffer32& operator>>(uint16 &value)
    {
        value = read<uint16>();
        value = DecodeFixed16((const unsigned char*)&value);
        return *this;
    }
    ByteBuffer32 &operator>>(uint32 &value)
    {
        value = read<uint32>();
        value = DecodeFixed32((const unsigned char*)&value);
        return *this;
    }
    ByteBuffer32& operator>>(uint64 &value)
    {
        value = read<uint64>();
        value = DecodeFixed64((const unsigned char*)&value);
        return *this;
    }

    //signed as in 2e complement
    ByteBuffer32& operator>>(int8 &value)
    {
        value = read<int8>();
        return *this;
    }
    ByteBuffer32& operator>>(int16 &value)
    {
        value = read<int16>();
        value = DecodeFixed16((const unsigned char*)&value);
        return *this;
    }
    ByteBuffer32& operator>>(int32 &value)
    {
        value = read<int32>();
        value = DecodeFixed32((const unsigned char*)&value);
        return *this;
    }
    ByteBuffer32& operator>>(int64 &value)
    {
        value = read<int64>();
        value = DecodeFixed64((const unsigned char*)&value);
        return *this;
    }

    ByteBuffer32& operator>>(float &value)
    {
        value = read<float>();
        return *this;
    }
    ByteBuffer32& operator>>(double &value)
    {
        value = read<double>();
        return *this;
    }
    template <typename T>
    ByteBuffer32& operator>>(T* &value)
    {
        value = read<T*>();
        return *this;
    }
    ByteBuffer32& operator>>(std::string& value)
    {
        value.clear();
        uint32 len = 0;
        operator>>(len);
        checkreadpos(len);

        value.resize(len);
        read(&(value[0]), value.length());
        return *this;
    }

    ByteBuffer32& operator>>(ByteBuffer32& value)
    {
        size_t size = 0;
        operator>>(size);
        checkreadpos(size);

        value.clear();
        read(value.appendReserve(size), size);
        return *this;
    }

    uint8 operator[](size_t pos)
    {
        return read<uint8>(pos);
    }

    size_t rpos() const
    {
        return _rpos;
    };

    size_t rpos(size_t rpos_)
    {
        _rpos = rpos_;
        if (_rpos > size())
            _rpos = size();
        return _rpos;
    };

    size_t wpos() const
    {
        return _wpos;
    }

    size_t wpos(size_t wpos_)
    {
        _wpos = wpos_;
        if (_wpos > size())
            _wpos = size();
        return _wpos;
    }

    // 主动调用，不支持大小端解码
    template <typename T> T read()
    {
        T r=read<T>(_rpos);
        _rpos += sizeof(T);
        return r;
    };
    template <typename T> T read(size_t pos) const
    {
        //assert(pos + sizeof(T) <= size() || PrintPosError(false,pos,sizeof(T)));
        if ( pos + sizeof(T) > size() )
        {
            throw ByteBufferException32( false, pos, size(), sizeof(T) );
        }
        return *((T const*)&_storage[pos]);
    }

    bool checkreadpos(size_t len)
    {
        if ( _rpos + len > size() )
        {
            throw ByteBufferException32( false, _rpos, size(), len );
            return false;
        }
        return true;
    }
    void read(uint8 *dest, size_t len)
    {
        //assert(_rpos  + len  <= size() || PrintPosError(false,_rpos,len));
        checkreadpos(len);

        memcpy_s(dest, len, &_storage[_rpos], len);
        _rpos += len;
    }
    void read(char *dest, size_t len)
    {
        read((uint8*)dest, len);
    }

    void read_pos(size_t len)
    {
        checkreadpos(len);
        _rpos += len;
    }

    const uint8 *contents() const { return &_storage[0]; }
    uint8* writeContents() { return &_storage[0]; }

    size_t size() const { return _storage.size(); }
    bool empty() const { return _storage.empty(); }

    void resize(size_t newsize)
    {
        _storage.resize(newsize);
        if (_rpos >= newsize)
            _rpos = 0;
        if (_wpos > newsize)
            _wpos = newsize;
    };
    void reserve(size_t ressize)
    {
        if (ressize > size()) _storage.reserve(ressize);
    };

    uint8* appendReserve(size_t cnt)
    {
        if (!cnt)
            return NULL;

        if (_storage.size() < _wpos + cnt)
            _storage.resize(_wpos + cnt);
        _wpos += cnt;
        return &_storage[_wpos - cnt];
    }
    void append(const char *src, size_t cnt)
    {
        return append((const uint8 *)src, cnt);
    }
    void append(const uint8 *src, size_t cnt)
    {
        if (!cnt) return;

        if (_storage.size() < _wpos + cnt)
            _storage.resize(_wpos + cnt);
        memcpy_s(&_storage[_wpos], cnt, src, cnt);
        _wpos += cnt;
    }
    void append(const ByteBuffer32& buffer)
    {
        if(buffer.wpos() > 0) append(buffer.contents(), buffer.wpos());
    }

    void put(size_t pos, const uint8 *src, size_t cnt)
    {
        //assert(pos + cnt <= size() || PrintPosError(true,pos,cnt));
        if ( pos + cnt > size() )
        {
            throw ByteBufferException32( true, pos, size(), cnt );
        }
        memcpy_s(&_storage[pos], cnt, src, cnt);
    }

protected:
    bool PrintPosError(bool add, size_t pos, size_t esize) const
    {
        return false;
    }

    size_t _rpos, _wpos;
    std::vector<uint8> _storage;

    unsigned char       _transformBuffer[8];
};

template <typename T> ByteBuffer32& operator<<(ByteBuffer32 &b, const std::vector<T> &v)
{
    b << (uint32)v.size();
    for (typename std::vector<T>::const_iterator i = v.begin(); i != v.end(); i++)
    {
        b << *i;
    }
    return b;
}

template <typename T> ByteBuffer32& operator>>(ByteBuffer32 &b, std::vector<T> &v)
{
    uint32 vsize;
    b >> vsize;
    v.clear();
    while(vsize--)
    {
        T t;
        b >> t;
        v.push_back(t);
    }
    return b;
}

template <typename T> ByteBuffer32& operator<<(ByteBuffer32 &b, const std::list<T> &v)
{
    b << (uint32)v.size();
    for (typename std::list<T>::const_iterator i = v.begin(); i != v.end(); i++)
    {
        b << *i;
    }
    return b;
}

template <typename T> ByteBuffer32& operator>>(ByteBuffer32 &b, std::list<T> &v)
{
    uint32 vsize;
    b >> vsize;
    v.clear();
    while(vsize--)
    {
        T t;
        b >> t;
        v.push_back(t);
    }
    return b;
}

template <typename A, typename B> ByteBuffer32& operator<<(ByteBuffer32& b, const std::pair<A, B>& p)
{
    b << p.first << p.second;
    return b;
}

template <typename A, typename B> ByteBuffer32& operator>>(ByteBuffer32 &b, std::pair<A, B>& p)
{
    b >> p.first >> p.second;
    return b;
}

template <typename K, typename V, typename _Compare> ByteBuffer32& operator<<(ByteBuffer32 &b, const std::map<K, V, _Compare> &m)
{
    b << (uint32)m.size();
    for (typename std::map<K, V>::const_iterator i = m.begin(); i != m.end(); i++)
    {
        b << i->first << i->second;
    }
    return b;
}

template <typename K, typename V, typename _Compare > ByteBuffer32& operator>>(ByteBuffer32 &b, std::map<K, V, _Compare> &m)
{
    uint32 msize;
    b >> msize;
    m.clear();
    while(msize--)
    {
        K k;
        V v;
        b >> k >> v;
        m.insert(std::make_pair(k, v));
    }
    return b;
}

template <typename K, typename V, typename _Compare> ByteBuffer32& operator<<(ByteBuffer32 &b, const std::multimap<K, V, _Compare> &m)
{
    b << (uint32)m.size();
    for (typename std::multimap<K, V>::const_iterator i = m.begin(); i != m.end(); i++)
    {
        b << i->first << i->second;
    }
    return b;
}

template <typename K, typename V, typename _Compare > ByteBuffer32& operator>>(ByteBuffer32 &b, std::multimap<K, V, _Compare> &m)
{
    uint32 msize;
    b >> msize;
    m.clear();
    while(msize--)
    {
        K k;
        V v;
        b >> k >> v;
        m.insert(std::make_pair(k, v));
    }
    return b;
}

template <typename K, typename V, typename _Compare> ByteBuffer32& operator<<(ByteBuffer32 &b, const std::unordered_map<K, V, _Compare> &m)
{
    b << (uint32)m.size();
    for (auto& v : m)
    {
        b << v.first << v.second;
    }
    return b;
}

template <typename K, typename V, typename _Compare > ByteBuffer32& operator>>(ByteBuffer32 &b, std::unordered_map<K, V, _Compare> &m)
{
    uint32 msize;
    b >> msize;
    m.clear();
    while(msize--)
    {
        K k;
        V v;
        b >> k >> v;
        m.insert(std::make_pair(k, v));
    }
    return b;
}

template <typename T> ByteBuffer32& operator<<(ByteBuffer32& b, const std::set<T>& s)
{
    b << (uint32)s.size();
    for ( typename std::set<T>::const_iterator i = s.begin(); i != s.end(); ++i )
    {
        b << *i;
    }
    return b;
}

template <typename T> ByteBuffer32& operator>>(ByteBuffer32& b, std::set<T>& s)
{
    uint32 size;
    b >> size;
    s.clear();
    while ( size-- )
    {
        T v;
        b >> v;
        s.insert( v );
    }
    return b;
}


#endif /* _UTIL_BYTEBUFFER32_H_ */
