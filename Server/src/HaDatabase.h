#pragma once
#include "HaConfig.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <mysql.h>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

class HaMysqlThread {
public:
	HaMysqlThread() {
		if (mysql_thread_init() != 0)
			throw std::runtime_error("数据库初始化失败");
	}
	~HaMysqlThread() { mysql_thread_end(); }
	HaMysqlThread(const HaMysqlThread&) = delete;
	HaMysqlThread& operator=(const HaMysqlThread&) = delete;
};

class HaDatabase {
public:
	using Cell = std::optional<std::string>;
	using Rows = std::vector<std::vector<Cell>>;

	class Lease {
	public:
		Lease(HaDatabase& pool, MYSQL* connection) : pool_(pool), connection_(connection) {}
		~Lease();
		Lease(const Lease&) = delete;
		Lease& operator=(const Lease&) = delete;
		MYSQL* get() const { return connection_; }
	private:
		HaDatabase& pool_;
		MYSQL* connection_;
	};

	explicit HaDatabase(DbConfig config) : config_(std::move(config)) {
		idle_.reserve(capacity_);}

	~HaDatabase();
	HaDatabase(const HaDatabase&) = delete;
	HaDatabase& operator=(const HaDatabase&) = delete;
	std::unique_ptr<Lease> acquire();
	void checkSchema();
	static Rows query(MYSQL* connection, const std::string& sql);
	static void execute(MYSQL* connection, const std::string& sql,
		const std::vector<std::string>& parameters = {});

private:
	friend class Lease;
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
