#include "HaConfig.h"

#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char* argv[])
{
	// 默认从进程当前工作目录读取 config.ini；
	// 也可通过第一个参数显式指定配置文件路径。
	const std::string configPath = argc > 1 ? argv[1] : "config.ini";

	HaConfig& config = HaConfig::instance();
	std::string error;

	if (!config.load(configPath, error))
	{
		std::cerr << "配置加载失败: " << error << '\n';
		return EXIT_FAILURE;
	}

	const ServerConfig& server = config.server();
	const DbConfig& db = config.db();

	// 仅输出非敏感字段，禁止输出数据库口令。
	std::cout << "配置加载成功\n"
		<< "配置文件: " << configPath << '\n'
		<< "服务端端口: " << server.port << '\n'
		<< "会话时长: " << server.sessionHours << " 小时\n"
		<< "日志目录: " << server.logDir << '\n'
		<< "证书文件: " << server.certFile << '\n'
		<< "私钥文件: " << server.keyFile << '\n'
		<< "数据库主机: " << db.host << '\n'
		<< "数据库端口: " << db.port << '\n'
		<< "数据库名: " << db.database << '\n'
		<< "数据库用户: " << db.user << '\n'
		<< "连接超时: " << db.acquireTimeOutSec << " 秒\n";

	return EXIT_SUCCESS;
}
