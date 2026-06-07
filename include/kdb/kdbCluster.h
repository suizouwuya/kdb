/******************************************************************************
 * Copyright (c) 2026 kdb. All rights reserved.
 *
 * For learning and communication only.
 ******************************************************************************/
#ifndef KDB_PUBLIC_KDBCLUSTER_H_
#define KDB_PUBLIC_KDBCLUSTER_H_
#include <kdbprec.h>
#include <kdbClusterDefine.h>
#include <kdbValue.h>

class KDB_DLLEXPORT kdbCluster
{
public:
    virtual ~kdbCluster() = default;

    // init -> registerNotice(可选) -> run -> stop
    // @param   path        the directory path of the kdb db
    // @param   configPath  the path of the config file
    virtual bool init(const std::string& configPath) = 0;
    virtual bool registerNotice(std::weak_ptr<kdbClusterNotice> notice) = 0;
    virtual bool run() = 0;
    virtual bool stop() = 0;

    // 是否可以写
    virtual bool isCanWrite() const = 0;
    // 是否可以读
    virtual bool isCanRead() const = 0;

    // 插入/修改数据
    virtual kdbReturnBool set(const std::string& k, const std::string& v) = 0;
    // 插入/修改数据，并判断值匹配（如果值不匹配，则修改失败）
    // @param   compare_v   比较的值，可以为空，匹配空值或不存在的值
    // @return  error: if can not write
    //          false: if compare_v not match
    virtual kdbReturnBool setIf(const std::string& k, const std::string& v, const std::string& compare_v) = 0;

    // 修改数据，如k不存在，则失败
    virtual kdbReturnBool update(const std::string& k, const std::string& v) = 0;
    // 修改数据，并判断值匹配（如果值不匹配，则修改失败）
    // @param   compare_v   比较的值，可以为空，匹配空值或不存在的值
    virtual kdbReturnBool updateIf(const std::string& k, const std::string& v, const std::string& compare_v) = 0;

    // 插入数据，如k存在，则失败
    virtual kdbReturnBool insert(const std::string& k, const std::string& v) = 0;

    // 判断数据是否存在
    // @return  1:exist
    //          0:not exist
    //          <0:error
    virtual kdbReturnBool ifexist(const std::string& k) = 0;
    // 获取数据
    // @param   v    返回的数据，如果k不存在，则v为空
    virtual bool get(const std::string& k, std::string& v) = 0;
    virtual bool getallKeys(std::vector<std::string>& keys) const = 0;
    virtual bool findKeys(const std::string& key, bool isContainChild, std::vector<std::string>& keys) const = 0;
};

KDB_CDLLEXPORT kdbCluster* getKdbClusterInstance();



#endif /* KDB_PUBLIC_KDBCLUSTER_H_ */
