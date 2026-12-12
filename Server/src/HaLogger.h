#pragma once
#include <filesystem>
#include <mutex>
#include <string>

class HaLogger {
public:
	explicit HaLogger(const std::string& directory);
	void write(const std::string& level, const std::string& message);
private:
	std::filesystem::path directory_;
	std::mutex mutex;
};