#include "HaBootstrap.h"
#include "HaDatabase.h"
#include <windows.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
struct Secret
{
    std::string value;
    ~Secret()
    {
        if (!value.empty())
        {
            OPENSSL_cleanse(value.data(), value.size());
        }
    }
};

std::string hex(const unsigned char *data, std::size_t length)
{
    constexpr char digits[] = "0123456789abcdef";
    std::string result(length * 2, '0');
    for (std::size_t i = 0; i < length; ++i)
    {
        result[i * 2] = digits[data[i] >> 4];
        result[i * 2 + 1] = digits[data[i] & 15];
    }
    return result;
}

std::string readConsole(const wchar_t *prompt, bool secret)
{
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD oldMode = 0;
    if (!GetConsoleMode(input, &oldMode))
    {
        throw std::runtime_error("初始化必须在交互式 Windows 控制台执行");
    }

    struct Restore
    {
        HANDLE handle;
        DWORD mode;
        ~Restore()
        {
            if (handle)
            {
                SetConsoleMode(handle, mode);
            }
        }
    } restore{nullptr, oldMode};

    if (secret && (oldMode & ENABLE_ECHO_INPUT))
    {
        if (!SetConsoleMode(input, oldMode & ~ENABLE_ECHO_INPUT))
        {
            throw std::runtime_error("控制台输入模式设置失败");
        }
        restore.handle = input;
    }
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD written = 0;
    const auto lengthPrompt = static_cast<DWORD>(std::char_traits<wchar_t>::length(prompt));
    if (!WriteConsoleW(output, prompt, lengthPrompt, &written, nullptr) || written != lengthPrompt)
    {
        throw std::runtime_error("无法显示提示，请使用交互式 Windows 控制台");
    }

    struct Buffer
    {
        std::array<wchar_t, 512> data{};
        ~Buffer()
        {
            SecureZeroMemory(data.data(), sizeof(data));
        }
    } buffer;
    DWORD read = 0;
    if (!ReadConsoleW(input, buffer.data.data(), static_cast<DWORD>(buffer.data.size() - 1), &read, nullptr))
    {
        throw std::runtime_error("控制台读取失败");
    }
    if (secret)
    {
        WriteConsoleW(output, L"\r\n", 2, &written, nullptr);
    }
    if (read == 0 || buffer.data[read - 1] != L'\n')
    {
        throw std::runtime_error("输入过长或未完整读取，请重新运行");
    }
    while (read && (buffer.data[read - 1] == L'\r' || buffer.data[read - 1] == L'\n'))
    {
        --read;
    }
    if (read == 0)
    {
        return {};
    }

    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, buffer.data.data(),
                                           static_cast<int>(read), nullptr, 0, nullptr, nullptr);
    if (length <= 0)
    {
        throw std::runtime_error("输入不是有效 Unicode");
    }
    std::string result(length, '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, buffer.data.data(), static_cast<int>(read),
                            result.data(), length, nullptr, nullptr) != length)
    {
        throw std::runtime_error("UTF-8 转换失败");
    }
    return result;
}

std::size_t characters(const std::string &value)
{
    std::size_t count = 0;
    for (unsigned char ch : value)
    {
        if ((ch & 0xc0) != 0x80)
        {
            ++count;
        }
    }
    return count;
}

} // namespace

void bootstrapAdmin(HaDatabase &database)
{
    auto lease = database.acquire();
    MYSQL *c = lease->get();
    const auto lock = HaDatabase::query(c, "SELECT GET_LOCK(CONCAT(DATABASE(), ':bootstrap-admin'), 3)");
    if (lock.size() != 1 || lock[0][0] != HaDatabase::Cell("1"))
    {
        throw std::runtime_error("管理员初始化锁获取失败");
    }
    struct Unlock
    {
        MYSQL *c;
        ~Unlock()
        {
            try
            {
                HaDatabase::query(c, "SELECT RELEASE_LOCK(CONCAT(DATABASE(), ':bootstrap-admin'))");
            }
            catch (...)
            {
                // Bootstrap 结束时连接池关闭，断开会话也会释放命名锁。
            }
        }
    } unlock{c};

    const auto requireEmptyUsers = [c] {
        if (!HaDatabase::query(c, "SELECT 1 FROM users LIMIT 1").empty())
        {
            throw std::runtime_error("users 非空，拒绝创建首个管理员");
        }
    };
    requireEmptyUsers();

    const std::string username = readConsole(L"用户名：", false);
    const std::string realName = readConsole(L"姓名：", false);
    if (username.empty() || realName.empty() || characters(username) > 32 || characters(realName) > 32)
    {
        throw std::runtime_error("用户名和姓名必须为 1～32 个字符");
    }
    Secret password{readConsole(L"密码：", true)};
    Secret confirmation{readConsole(L"再次输入密码：", true)};
    const auto length = characters(password.value);
    if (length < 8 || length > 128 || password.value != confirmation.value)
    {
        throw std::runtime_error("密码须为 8～128 个字符且两次输入一致");
    }

    std::array<unsigned char, 16> salt{};
    std::array<unsigned char, 32> derived{};
    if (RAND_bytes(salt.data(), static_cast<int>(salt.size())) != 1)
    {
        throw std::runtime_error("安全随机盐生成失败");
    }
    constexpr int iterations = 310000;
    if (PKCS5_PBKDF2_HMAC(password.value.data(), static_cast<int>(password.value.size()), salt.data(),
                          static_cast<int>(salt.size()), iterations, EVP_sha256(),
                          static_cast<int>(derived.size()), derived.data()) != 1)
    {
        throw std::runtime_error("密码派生失败");
    }
    const std::string hash = hex(derived.data(), derived.size());
    OPENSSL_cleanse(derived.data(), derived.size());

    // 命名锁覆盖整个初始化过程，事务只覆盖最终复查和写入。
    HaTransaction transaction(c);
    requireEmptyUsers();
    HaDatabase::execute(
        c,
        "INSERT INTO users(username,password_hash,salt,password_algorithm,"
        "password_iterations,role,company_id,real_name) "
        "VALUES(?,?,?,'PBKDF2-HMAC-SHA256',?,'admin',NULL,?)",
        {username, hash, hex(salt.data(), salt.size()), std::to_string(iterations), realName});
    transaction.commit();
    std::cout << "首个管理员创建成功\n";
}
