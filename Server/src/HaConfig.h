#pragma once
#include <string>

struct DbConfig
{
	std::string host = "127.0.0.1";
	unsigned int port = 3306;
	std::string user;
	std::string password;
	std::string database;
	unsigned int acquireTimeOutSec = 3;
};

struct ServerConfig
{
	unsigned int port = 8080;
	unsigned int sessionHours = 8;
	std::string certFile;
	std::string keyFile;
	std::string logDir = "logs";
};

class HaConfig {
public:
	static HaConfig& instance();

	bool load(const std::string& path, std::string& error);

	const ServerConfig& server() const { return server_; }
	const DbConfig& db() const { return db_; }

private:
	HaConfig() = default;

	ServerConfig server_;
	DbConfig db_;
};
