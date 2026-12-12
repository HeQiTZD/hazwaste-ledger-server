#include "HaDatabase.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <mysql.h>
#include <array>
#include <chrono>
#include <stdexcept>
#include <utility>

namespace {
std::runtime_error dbError(MYSQL *c)
{
    // 不附带原始 SQL 或驱动错误文本，避免参数及口令进入日志。
    return std::runtime_error("数据库操作失败，错误码 "
                              + std::to_string(mysql_errno(c)));
}
}

HaMysqlThread::HaMysqlThread()
{
    if (mysql_thread_init() != 0) {
        throw std::runtime_error("数据库初始化失败");
    }
}

HaMysqlThread::~HaMysqlThread()
{
    mysql_thread_end();
}

HaDatabase::Lease::Lease(HaDatabase &pool, MYSQL *connection)
    : pool_(pool), connection_(connection)
{
}

HaDatabase::Lease::~Lease() {
    pool_.release(connection_);
}

MYSQL *HaDatabase::Lease::get() const
{
    return connection_;
}

HaDatabase::HaDatabase(DbConfig config) : config_(std::move(config))
{
    idle_.reserve(capacity_);
}

HaDatabase::~HaDatabase()
{
    // 销毁连接池前，调用方必须停止所有工作线程并归还借用。
    for (MYSQL *c : idle_) {
        mysql_close(c);
    }
}

MYSQL *HaDatabase::connect()
{
    MYSQL *c = mysql_init(nullptr);
    if (!c) {
        throw std::runtime_error("数据库连接分配失败");
    }
    try {
        // 读取超时要给 Bootstrap 的 3 秒命名锁等待留出响应时间。
        constexpr unsigned int readTimeout = 10;
        constexpr unsigned int writeTimeout = 10;
        if (mysql_options(c, MYSQL_OPT_CONNECT_TIMEOUT, &config_.acquireTimeOutSec) != 0 ||
            mysql_options(c, MYSQL_OPT_READ_TIMEOUT, &readTimeout) != 0 ||
            mysql_options(c, MYSQL_OPT_WRITE_TIMEOUT, &writeTimeout) != 0) {
            throw dbError(c);
        }
        if (!mysql_real_connect(c, config_.host.c_str(), config_.user.c_str(),
                                config_.password.c_str(), config_.database.c_str(),
                                config_.port, nullptr, 0)) {
            throw dbError(c);
        }
        if (mysql_set_character_set(c, "utf8mb4") != 0) {
            throw dbError(c);
        }
        execute(c, "SET time_zone = '+08:00'");
        execute(c, "SET SESSION sql_mode = 'STRICT_TRANS_TABLES,NO_ENGINE_SUBSTITUTION'");
        return c;
    } catch (...) {
        mysql_close(c);
        throw;
    }
}

std::unique_ptr<HaDatabase::Lease> HaDatabase::acquire()
{
    const auto deadline = std::chrono::steady_clock::now()
                          + std::chrono::seconds(config_.acquireTimeOutSec);
    std::unique_lock<std::mutex> lock(mutex_);
    if (!ready_.wait_until(lock, deadline, [&] {
            return !idle_.empty() || total_ < capacity_;
        })) {
        throw std::runtime_error("等待数据库连接超时");
    }

    MYSQL *c = nullptr;
    if (!idle_.empty()) {
        c = idle_.back();
        idle_.pop_back();
        lock.unlock();
        if (mysql_ping(c) != 0) {
            mysql_close(c);
            c = nullptr;
        }
    } else {
        ++total_;
        lock.unlock();
    }
    try {
        if (!c) {
            c = connect();
        }
        return std::unique_ptr<Lease>(new Lease(*this, c));
    } catch (...) {
        if (c) {
            mysql_close(c);
        }
        std::lock_guard<std::mutex> guard(mutex_);
        --total_;
        ready_.notify_one();
        throw;
    }
}

void HaDatabase::release(MYSQL *c) noexcept
{
    // 清除遗漏的事务；连接异常时不放回池中。
    const bool healthy = mysql_rollback(c) == 0;
    if (!healthy) {
        mysql_close(c);
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (healthy) {
            idle_.push_back(c);
        } else {
            --total_;
        }
    }
    ready_.notify_one();
}

HaDatabase::Rows HaDatabase::query(MYSQL *c, const std::string &sql)
{
    if (mysql_real_query(c, sql.data(),
                         static_cast<unsigned long>(sql.size())) != 0) {
        throw dbError(c);
    }
    using Result = std::unique_ptr<MYSQL_RES, decltype(&mysql_free_result)>;
    Result result(mysql_store_result(c), mysql_free_result);
    if (!result) {
        throw dbError(c);
    }
    Rows rows;
    while (MYSQL_ROW row = mysql_fetch_row(result.get())) {
        unsigned long *lengths = mysql_fetch_lengths(result.get());
        if (!lengths) {
            throw dbError(c);
        }
        std::vector<Cell> cells;
        for (unsigned int i = 0; i < mysql_num_fields(result.get()); ++i) {
            if (row[i]) {
                cells.emplace_back(std::string(row[i], lengths[i]));
            } else {
                cells.emplace_back(std::nullopt);
            }
        }
        rows.push_back(std::move(cells));
    }
    if (mysql_errno(c) != 0) {
        throw dbError(c);
    }
    return rows;
}

void HaDatabase::execute(MYSQL *c, const std::string &sql,
                         const std::vector<std::string> &parameters)
{
    using Statement = std::unique_ptr<MYSQL_STMT, decltype(&mysql_stmt_close)>;
    Statement statement(mysql_stmt_init(c), mysql_stmt_close);
    if (!statement) {
        throw dbError(c);
    }
    const auto fail = [&] {
        return std::runtime_error("数据库预处理操作失败，错误码 " + std::to_string(mysql_stmt_errno(statement.get())));
    };
    if (mysql_stmt_prepare(statement.get(), sql.data(),
                           static_cast<unsigned long>(sql.size())) != 0) {
        throw fail();
    }
    if (mysql_stmt_param_count(statement.get()) != parameters.size()) {
        throw std::runtime_error("SQL 参数数量不匹配");
    }

    std::vector<MYSQL_BIND> bindings(parameters.size());
    std::vector<unsigned long> lengths(parameters.size());
    for (std::size_t i = 0; i < parameters.size(); ++i) {
        lengths[i] = static_cast<unsigned long>(parameters[i].size());
        bindings[i].buffer_type = MYSQL_TYPE_STRING;
        bindings[i].buffer = const_cast<char *>(parameters[i].data());
        bindings[i].buffer_length = lengths[i];
        bindings[i].length = &lengths[i];
    }
    if (!bindings.empty() &&
        mysql_stmt_bind_param(statement.get(), bindings.data()) != 0) {
        throw fail();
    }
    if (mysql_stmt_execute(statement.get()) != 0) {
        throw fail();
    }
}

HaTransaction::HaTransaction(MYSQL *c) : connection_(c)
{
    // MySQL 8.4 不支持预处理这条固定事务控制语句。
    if (mysql_query(connection_, "START TRANSACTION") != 0) {
        throw dbError(connection_);
    }
}

HaTransaction::~HaTransaction()
{
    if (!committed_) {
        mysql_rollback(connection_);
    }
}

void HaTransaction::commit()
{
    if (committed_) {
        throw std::runtime_error("事务已经提交");
    }
    if (mysql_commit(connection_) != 0) {
        throw dbError(connection_);
    }
    committed_ = true;
}

void HaDatabase::checkSchema()
{
    auto lease = acquire();
    MYSQL *c = lease->get();
    const std::array<std::pair<const char *, const char *>, 9> tables{{
        {"users", "id,username,password_hash,salt,password_algorithm,password_iterations,role,company_id,real_name,status,failed_count,locked_until,created_at,updated_at"},
        {"companies", "id,company_name,company_type,credit_code,contact_person,contact_phone,address,status,created_at,updated_at"},
        {"waste_categories", "id,code,name,danger_props,remark,status,created_at,updated_at"},
        {"manifests", "id,manifest_no,producer_company_id,transporter_company_id,receiver_company_id,producer_name_snapshot,producer_contact_snapshot,producer_phone_snapshot,transporter_name_snapshot,transporter_contact_snapshot,transporter_phone_snapshot,receiver_name_snapshot,receiver_contact_snapshot,receiver_phone_snapshot,status,transfer_date,vehicle_plate,driver_name,driver_phone,remark,create_user_id,created_at,submit_time,accept_time,ship_time,sign_time,complete_time,cancel_time,updated_at"},
        {"waste_ledger", "id,owner_company_id,ledger_type,source_manifest_id,source_manifest_no,produce_date,process_source,waste_name,category_id,category_code_snapshot,category_name_snapshot,physical_form,quantity,quantity_unit,remaining_quantity,disposal_method,storage_location,status,remark,created_by,created_at,updated_at"},
        {"manifest_items", "id,manifest_id,ledger_id,waste_name,category_id,category_code_snapshot,category_name_snapshot,physical_form,quantity,quantity_unit,disposal_method,created_at"},
        {"operation_logs", "id,user_id,attempted_username,username,role,action,object_type,object_id,result,detail,request_id,created_at"},
        {"idempotency_records", "id,user_id,request_key,request_hash,method,path,state,response_status,response_body,created_at,updated_at"},
        {"manifest_daily_sequences", "seq_date,`last_value`,updated_at"}
    }};
    for (const auto &table : tables) {
        const std::string name = table.first;
        const auto metadata = query(c,
                                    "SELECT ENGINE,TABLE_COLLATION FROM information_schema.TABLES "
                                    "WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='" +
                                        name + "'");
        if (metadata.size() != 1 || metadata[0][0] != Cell("InnoDB") ||
            !metadata[0][1] || metadata[0][1]->rfind("utf8mb4_", 0) != 0) {
            throw std::runtime_error("表缺失或引擎/字符集不符：" + name);
        }
        try {
            query(c, "SELECT " + std::string(table.second)
                         + " FROM `" + name + "` LIMIT 0");
        } catch (const std::runtime_error &error) {
            throw std::runtime_error("字段检查失败：" + name + "，" + error.what());
        }
    }
    const auto types = query(c,
                             "SELECT COLUMN_NAME,COLUMN_TYPE FROM information_schema.COLUMNS "
                             "WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='users' AND "
                             "COLUMN_NAME IN ('password_hash','salt','password_iterations') "
                             "ORDER BY COLUMN_NAME");
    const Rows expected{{Cell("password_hash"), Cell("char(64)")},
                        {Cell("password_iterations"), Cell("int")},
                        {Cell("salt"), Cell("char(32)")}};
    if (types != expected) {
        throw std::runtime_error("用户密码字段类型不符");
    }
}
