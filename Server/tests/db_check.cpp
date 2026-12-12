#include <winsock2.h>
#include <mysql.h>
#include "HaDatabase.h"
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <set>
#include <thread>
void checkTransaction(HaDatabase &database)
{
    auto lease = database.acquire();
    MYSQL *c = lease->get();
    HaDatabase::execute(c, "CREATE TEMPORARY TABLE ha_transaction_check(n INT) ENGINE=InnoDB");
    {
        HaTransaction transaction(c);
        HaDatabase::execute(c, "INSERT INTO ha_transaction_check VALUES(?)", {"1"});
    }
    auto rows = HaDatabase::query(c, "SELECT COUNT(*) FROM ha_transaction_check");
    if (rows.at(0).at(0) != HaDatabase::Cell("0"))
    {
        throw std::runtime_error("自动回滚自检失败");
    }
    {
        HaTransaction transaction(c);
        HaDatabase::execute(c, "INSERT INTO ha_transaction_check VALUES(?)", {"2"});
        transaction.commit();
    }
    rows = HaDatabase::query(c, "SELECT COUNT(*) FROM ha_transaction_check");
    if (rows.at(0).at(0) != HaDatabase::Cell("1"))
    {
        throw std::runtime_error("提交自检失败");
    }
    HaDatabase::execute(c, "DROP TEMPORARY TABLE ha_transaction_check");
}
void checkPool(HaDatabase &db, unsigned timeout)
{
    std::vector<std::unique_ptr<HaDatabase::Lease>> held;
    std::set<MYSQL *> handles;
    for (int i = 0; i < 20; ++i)
    {
        held.push_back(db.acquire());
        if (!handles.insert(held.back()->get()).second)
        {
            throw std::runtime_error("连接重复借出");
        }
    }
    auto begin = std::chrono::steady_clock::now();
    bool expired = false;
    try
    {
        auto extra = db.acquire();
    }
    catch (const std::runtime_error &ex)
    {
        if (std::string(ex.what()) != "等待数据库连接超时")
        {
            throw;
        }
        expired = true;
    }
    if (!expired || std::chrono::steady_clock::now() - begin < std::chrono::seconds(timeout))
    {
        throw std::runtime_error("连接池超时异常");
    }
    held.pop_back();
    auto worker = std::async(std::launch::async, [&db] {
        HaMysqlThread thread;
        try
        {
            auto lease = db.acquire();
            HaDatabase::query(lease->get(), "SELECT 1");
            throw 1;
        }
        catch (int)
        {
            // 模拟业务异常退出作用域。
        }
    });
    worker.get();
    auto recovered = db.acquire();
    HaDatabase::query(recovered->get(), "SELECT 1");
}

int main()
{
    if (mysql_library_init(0, nullptr, nullptr) != 0)
    {
        return 1;
    }
    int result = 1;
    try
    {
        auto &config = HaConfig::instance();
        std::string error;
        if (!config.load("config.test.ini", error))
        {
            throw std::runtime_error(error);
        }
        HaMysqlThread thread;
        HaDatabase db(config.db());
        db.checkSchema();
        checkTransaction(db);
        std::vector<std::future<void>> jobs;
        std::mutex guard;
        std::set<std::string> active;
        for (int i = 0; i < 32; ++i)
        {
            jobs.push_back(std::async(std::launch::async, [&] {
                HaMysqlThread thread;
                for (int j = 0; j < 10; ++j)
                {
                    auto lease = db.acquire();
                    auto id = HaDatabase::query(lease->get(), "SELECT CONNECTION_ID()").at(0).at(0).value();
                    {
                        std::lock_guard<std::mutex> lock(guard);
                        if (!active.insert(id).second)
                        {
                            throw std::runtime_error("duplicate");
                        }
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    std::lock_guard<std::mutex> lock(guard);
                    active.erase(id);
                }
            }));
        }
        for (auto &job : jobs)
        {
            job.get();
        }
        std::cout << "32 x 10 OK\n";
        checkPool(db, config.db().acquireTimeOutSec);
        std::cout << "数据库自检通过\n";
        result = 0;
    }
    catch (const std::exception &ex)
    {
        std::cerr << ex.what() << '\n';
    }
    mysql_library_end();
    return result;
}
