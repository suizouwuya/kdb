/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBVALUE_H_
#define KDB_UTIL_KDBVALUE_H_

#include <kdbprec.h>
#include <ByteBuffer32.h>
#include <kdbFormat.h>

/**
 * Usage:
 *   kdbValueWith<int, 0> _var1;
 */
template<typename TYPE, TYPE DEFAULT_VALUE=TYPE()>
struct kdbValueWith
{
    bool _isset = false;
    TYPE _value = DEFAULT_VALUE;

    kdbValueWith() = default;
    explicit kdbValueWith(const TYPE& value) : _value(value), _isset(true) {}
    explicit kdbValueWith(TYPE&& val) : _value(std::move(val)), _isset(true) {}
    kdbValueWith(const kdbValueWith&) = default;
    kdbValueWith(kdbValueWith&&) = default;

    kdbValueWith& operator=(const kdbValueWith&) = default;
    kdbValueWith& operator=(kdbValueWith&&) = default;
    kdbValueWith& operator= (const TYPE& value) { _value = value; _isset = true; return *this; }
    kdbValueWith& operator= (const TYPE&& value) { _value = std::move(value); _isset = true; return *this; }

    // 这样会跳过 isset，所以这里不开放
    // operator TYPE&() { return _value; }
    operator const TYPE&() const { return _value; }
    TYPE& value() { return _value; }
    const TYPE& value() const { return _value; }
    bool isSet() const { return _isset; }

    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const kdbValueWith& value) {
        buf << value._isset << value._value;
        return buf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, kdbValueWith& value) {
        buf >> value._isset >> value._value;
        return buf;
    }
};

/**
 * Usage:
 *      返回值为kdbReturnInt或kdbReturnBool
 *      可以通过kdbError 或直接赋值 int或bool值
 *      kdbReturnInt func() { return kdbError("error of what"); }
 *      kdbReturnInt func() { return 1; }
 *      kdbReturnInt a; if (a.hasError()) { printf("%s", a.error()); }
 */
struct kdbError
{
    kdbError(const string& err) : _strerr(err),_errno(0) {}
    kdbError(const kdbError& err) : _strerr(err._strerr),_errno(err._errno) {}
    kdbError(int err) : _errno(err) {}
    kdbError(int err, const string& reason) : _strerr(reason), _errno(err) {}
    virtual ~kdbError(){}

    virtual bool hasError() const { return ((_errno != 0) || !_strerr.empty()); }
    int err() const { return _errno; }
    const char* error()
    {
        if (!_strerr.empty()) return _strerr.c_str();
        if (_errno != 0) {
            _strerr = kdbFormat::format("errno is %d", _errno);
            return _strerr.c_str();
        }
        return "no error";
    }

protected:
    kdbError() : _errno(0){}
private:
    string  _strerr;
    int     _errno;
};
struct kdbReturnInt : public kdbError
{
    kdbReturnInt() : _value(0) {}
    kdbReturnInt(const kdbError& err) : kdbError(err), _value(0) {}
    kdbReturnInt(int n) : _value(n) {}
    kdbReturnInt(int n, const kdbError& err) : kdbError(err), _value(n) {}
    kdbReturnInt& operator=(int n) { _value = n; return *this; }
    int& value() { return _value; }
    bool operator!() const { return (hasError() || !_value); }
    operator bool() const
    {
        if (hasError())
            return false;
        return (_value != 0);
    }
private:
    int _value;
};
struct kdbReturnBool : public kdbError
{
    kdbReturnBool() : _value(false) {}
    kdbReturnBool(const kdbError& err) : kdbError(err), _value(0) {}
    kdbReturnBool(bool b) : _value(b) {}
    kdbReturnBool(bool b, const kdbError& err) : kdbError(err), _value(b) {}
    kdbReturnBool& operator=(bool b) { _value = b; return *this; }
    bool& value() { return _value; }
    operator bool() const
    {
        if (hasError())
            return false;
        return _value;
    }
private:
    bool _value;
};


template <typename T>
struct kdbDefaultEqual
{
    bool operator()(const T& a, const T& b) const {
        return a == b;
    }
};
template <>
struct kdbDefaultEqual<char*> {
    bool operator()(const char* a, const char* b) const {
        if (a == nullptr) a = "";
        if (b == nullptr) b = "";
        return std::strcmp(a, b) == 0;
    }
};
template <typename T, typename Comparator =kdbDefaultEqual<T> >
class kdbCondition
{
public:
    enum emConditionCheck {
        CHECK_NO,
        CHECK_NOT_EXIST,
        CHECK_EXIST,
        CHECK_EXIST_EQUAL,
        CHECK_EXIST_NOT_EQUAL,
        CHECK_EQUAL,
        CHECK_NOT_EQUAL
    };

    kdbCondition():_cond(CHECK_NO),_isErrorIfNotMatch(true){}
    kdbCondition(emConditionCheck cond):_cond(cond),_comparev(),_isErrorIfNotMatch(true){}
    kdbCondition(emConditionCheck cond, const T& v):_cond(cond),_comparev(v),_isErrorIfNotMatch(true){}
    kdbCondition(const kdbCondition<T>& c):_cond(c._cond),_comparev(c._comparev),_isErrorIfNotMatch(true){}
    kdbCondition(bool errorIfNotMatch, emConditionCheck cond):_cond(cond),_comparev(),_isErrorIfNotMatch(errorIfNotMatch){}
    kdbCondition(bool errorIfNotMatch, emConditionCheck cond, const T& v):_cond(cond),_comparev(v),_isErrorIfNotMatch(errorIfNotMatch){}
    kdbCondition(bool errorIfNotMatch, const kdbCondition<T>& c):_cond(c._cond),_comparev(c._comparev),_isErrorIfNotMatch(errorIfNotMatch){}

    bool empty() const { return _cond == CHECK_NO; }
    operator bool() const { return !empty(); }
    bool isErrorIfNotMatch() const { return _isErrorIfNotMatch; }
    bool checkMatch(bool isExist, const T& v) const {
        if (_cond == CHECK_NO)
            return true;
        if (_cond == CHECK_NOT_EXIST)
            return !isExist;
        if (_cond == CHECK_EXIST)
            return isExist;
        if (_cond == CHECK_EXIST_EQUAL || _cond == CHECK_EXIST_NOT_EQUAL)
        {
            if (!isExist)
                return false;
        }
        if (_cond == CHECK_EXIST_EQUAL || _cond == CHECK_EQUAL)
        {
            return _comparator(_comparev, v);
        }
        return !_comparator(_comparev, v);
    }
    bool checkMatch(bool isExist) const { return checkMatch(isExist, T()); }
    bool checkMatch(const T& v) const { return checkMatch(true, v); }
private:
    emConditionCheck    _cond;
    T               _comparev;
    bool            _isErrorIfNotMatch;
    Comparator      _comparator;
};

/**
 * func(ConditionCharp(ConditionCharp::CHECK_EQUAL, "123"))
 */
typedef kdbCondition<string> kdbConditionString;
typedef kdbCondition<const char*> kdbConditionCharp;

#endif /* KDB_UTIL_KDBVALUE_H_ */
