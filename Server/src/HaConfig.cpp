#include "HaConfig.h"

#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <utility>

namespace {
	/**
	* @brief 删除字符串两端的 ASCII 空白,不改动中间内容，也不逐字节处理中文字符
	* @param 字符串
	* @return 字符串
	*/
	std::string trim(const std::string& text)
	{
		const auto first = text.find_first_not_of(" \t\r\n");
		if (first == std::string::npos)
		{
			return {};
		}

		const auto last = text.find_last_not_of(" \t\r\n");
		return text.substr(first, last - first + 1);// 从下标 `first` 开始截取,长度：`last - first + 1`（包含 `first` 和 `last` 两个端点）；返回截取得到的子串
	}

	/**
	* @brief 严格解析无符号整数：不接受负数、小数和“8080abc”等输入,from_chars 不抛异常，且能检测整数溢出
	*/
	bool parseUnsigned(const std::string& text, unsigned int minimum, unsigned int maximum, unsigned int& output)
	{
		unsigned int number = 0;

		const char* begin = text.data();
		const char* end = begin + text.size();

		const auto result = std::from_chars(begin, end, number);

		if (result.ec != std::errc{} || result.ptr != end ||
			number < minimum || number > maximum)
		{
			return false;
		}

		output = number;
		return true;
	}

	struct NumberField
	{
		unsigned int* target;
		unsigned int minimum;
		unsigned int maximum;
	};
}// namespace

HaConfig& HaConfig::instance()
{
	static HaConfig config;
	return config;
}

bool HaConfig::load(const std::string& path, std::string& error)
{
	error.clear();

	std::ifstream input(path);
	if (!input.is_open())
	{
		error = "无法打开配置文件,请检查路径和读取权限";
		return false;
	}

	ServerConfig nextServer;
	DbConfig nextDb;

	const std::map<std::string, std::string*> stringFields
	{
		{ "server.certFile", &nextServer.certFile },
		{ "server.keyFile", &nextServer.keyFile },
		{ "server.logDir", &nextServer.logDir },

		{ "mysql.host", &nextDb.host },
		{ "mysql.user", &nextDb.user },
		{ "mysql.password", &nextDb.password },
		{ "mysql.database", &nextDb.database }
	};

	const std::map<std::string, NumberField> numberFields
	{
		{ "server.port",{ &nextServer.port, 1, 65535 } },
		{ "server.sessionHours",{ &nextServer.sessionHours, 1, 24 } },
		{ "mysql.port",{ &nextDb.port, 1, 65535 } },
		{ "mysql.acquireTimeOutSec",
			{ &nextDb.acquireTimeOutSec, 1, 300 } }
	};

	std::set<std::string> seendFields;
	std::string section;
	std::string line;
	std::size_t lineNumber = 0;

	const auto fail = [&](const std::string& reason)
		{
			error = "配置文件第" + std::to_string(lineNumber) + "行: " + reason;
			return false;
		};

	while (std::getline(input, line)) {
		++lineNumber;

		if (lineNumber == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0)
		{
			line.erase(0, 3);
		}

		line = trim(line);

		if (line.empty() || line.front() == ';' || line.front() == '#')
		{
			continue;
		}

		if (line.front() == '[')
		{
			if (line.back() != ']')
			{
				return fail("分区格式错误");
			}

			section = trim(line.substr(1, line.size() - 2));

			if (section != "server" && section != "mysql")
			{
				return fail("未知配置分区");
			}

			continue;
		}

		if (section.empty())
		{
			return fail("配置项必须放在分区内");
		}

		const auto equalPosition = line.find('=');
		if (equalPosition == std::string::npos)
		{
			return fail("配置项缺少等号");
		}

		const std::string key = trim(line.substr(0, equalPosition));
		const std::string value = trim(line.substr(equalPosition + 1));

		if (key.empty())
		{
			return fail("配置项名称不能为空");
		}

		const std::string fullKey = section + "." + key;
		
		const auto stringIt = stringFields.find(fullKey);
		const auto numberIt = numberFields.find(fullKey);

		if (stringIt == stringFields.end() && numberIt == numberFields.end())
		{
			return fail("未知配置项：" + fullKey);
		}

		if (!seendFields.insert(fullKey).second)
		{
			return fail("配置项重复：" + fullKey);
		}

		if (stringIt != stringFields.end())
		{
			*stringIt->second = value;
		}
		else
		{
			const NumberField& field = numberIt->second;

			if (!parseUnsigned(value, field.minimum, field.maximum, *field.target))
			{
				return fail(fullKey + " 必须是 "
					+ std::to_string(field.minimum) + "～"
					+ std::to_string(field.maximum)
					+ " 范围内的整数");
			}
		}
	}

	if (input.bad() || (input.fail() && !input.eof()))
	{
		error = "读取配置文件失败";
		return false;
	}

	for (const auto& entry : stringFields)
	{
		if (entry.first == "mysql.password")
		{
			continue;
		}

		if (entry.second->empty())
		{
			error = "配置项缺失或为空：" + entry.first;
			return false;
		}
	}

	if (seendFields.count("mysql.password") == 0)
	{
		error = "缺少配置项：mysql.password";
		return false;
	}
	
	server_ = std::move(nextServer);
	db_ = std::move(nextDb);
	return true;
}
