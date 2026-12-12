#include "HaLogger.h"
#include <ctime>
#include <fstream>
#include <iomanip>
#include <stdexcept>

HaLogger::HaLogger(const std::string& directory) : directory_(directory)
{
	std::filesystem::create_directories(directory_);
	write("INFO", "运行日志初始化完成");
}

void HaLogger::write(const std::string& level, const std::string& message)
{
	std::lock_guard<std::mutex> lock(mutex);
	const std::time_t now = std::time(nullptr);
	std::tm local{};
	if (localtime_s(&local, &now) != 0)
	{
		throw std::runtime_error("日志时间转换失败");
	}
	char date[16]{};
	std::strftime(date, sizeof(date), "%Y-%m-%d", &local);
	std::ofstream output(directory_ / (std::string(date) + ".log"), std::ios::app | std::ios::binary);
	if (!output)
	{
		throw std::runtime_error("运行日志文件无法打开");
	}
	std::string safe = message;
	for (char& ch : safe)
	{
		if (ch == '\r' || ch == '\n')
		{
			ch = ' ';
		}
	}
	output << std::put_time(&local, "%Y-%m-%d %H:%M:%S") << " [" << level << "] " << safe << '\n';
	output.flush();
	if (!output)
	{
		throw std::runtime_error("运行日志写入文件失败");
	}
}
