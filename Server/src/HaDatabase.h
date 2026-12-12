#pragma once
#include "HaConfig.h"
#include <cstddef>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

// 与当前 MySQL C API 中的结构体标签一致；此处只使用连接指针。
struct MYSQL;

class HaMysqlThread {
public:
	HaMysqlThread();
	~HaMysqlThread();
	HaMysqlThread(const HaMysqlThread&) = delete;
	HaMysqlThread& operator=(const HaMysqlThread&) = delete;
};

class HaDatabase {
public:
	using Cell = std::optional<std::string>;
	using Rows = std::vector<std::vector<Cell>>;

	class Lease {
	public:
		~Lease();
		Lease(const Lease&) = delete;
		Lease& operator=(const Lease&) = delete;
		MYSQL* get() const;
	private:
		friend class HaDatabase;
		Lease(HaDatabase& pool, MYSQL* connection);
		HaDatabase& pool_;
		MYSQL* connection_;
	};

	explicit HaDatabase(DbConfig config);

	~HaDatabase();
	HaDatabase(const HaDatabase&) = delete;
	HaDatabase& operator=(const HaDatabase&) = delete;
	std::unique_ptr<Lease> acquire();
	void checkSchema();
	static Rows query(MYSQL* connection, const std::string& sql);
	static void execute(MYSQL* connection, const std::string& sql,
		const std::vector<std::string>& parameters = {});

private:
	MYSQL* connect();
	void release(MYSQL* connection) noexcept;

	DbConfig config_;
	std::mutex mutex_;
	std::condition_variable ready_;

	std::vector<MYSQL*> idle_;
	std::size_t total_ = 0;
	static constexpr std::size_t capacity_ = 20;
};

class HaTransaction {
public:
	explicit HaTransaction(MYSQL* connection);
	~HaTransaction();
	HaTransaction(const HaTransaction&) = delete;
	HaTransaction& operator=(const HaTransaction&) = delete;
	void commit();

private:
	MYSQL* connection_;
	bool committed_ = false;
};
