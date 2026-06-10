/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef CPPCOMMON_SRC_CPPUTILS_DEFER_H_
#define CPPCOMMON_SRC_CPPUTILS_DEFER_H_

template<typename F>
class _Defer
{
    F _f;
    bool _moved;
public:
    _Defer(const _Defer &) = delete;
    template<typename Callable>
    _Defer(Callable&& f) : _f(std::forward<Callable>(f)),_moved(false) {}
    _Defer(_Defer && other) : _f(std::move(other._f)),_moved(other._moved) {
        other._moved = true;
    }
    ~ _Defer() {
        if (!_moved) _f();
    }
};

struct _DeferConstruct {
    template<typename F>
    _Defer<F> operator<<(F && f) {
        return _Defer<F>(std::forward<F>(f));
    }
};

#define defer_expand_detail(mark) auto _defer_expand_unic_## mark= _DeferConstruct() << [&]
#define defer_expand(mark) defer_expand_detail(mark)

// usage:
//      defer { ... };
#define defer defer_expand(__COUNTER__)

#endif /* CPPCOMMON_SRC_CPPUTILS_DEFER_H_ */
