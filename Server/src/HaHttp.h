#pragma once
#include "httplib.h"
#include <openssl/rand.h>
#include <array>
#include <stdexcept>
#include <string>

inline std::string newRequestId()
{
    std::array<unsigned char, 16> bytes{};
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1)
    {
        throw std::runtime_error("requestId 生成失败");
    }
    bytes[6] = static_cast<unsigned char>((bytes[6] & 15) | 0x40);
    bytes[8] = static_cast<unsigned char>((bytes[8] & 63) | 0x80);
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (std::size_t i = 0; i < bytes.size(); ++i)
    {
        if (i == 4 || i == 6 || i == 8 || i == 10)
        {
            result += '-';
        }
        result += digits[bytes[i] >> 4];
        result += digits[bytes[i] & 15];
    }
    return result;
}

inline std::string ensureRequestId(httplib::Response &response)
{
    auto id = response.get_header_value("X-Request-Id");
    if (id.empty())
    {
        id = newRequestId();
        response.set_header("X-Request-Id", id);
    }
    return id;
}

inline void httpError(httplib::Response &response, int status)
{
    const char *message = "内部错误";
    switch (status)
    {
    case 400:
        message = "参数错误";
        break;
    case 401:
        message = "请先登录";
        break;
    case 403:
        message = "无权访问";
        break;
    case 404:
        message = "对象不存在";
        break;
    case 405:
        message = "请求方法不允许";
        break;
    case 409:
        message = "状态或并发冲突";
        break;
    case 413:
        message = "请求体过大";
        break;
    case 414:
        message = "请求地址过长";
        break;
    default:
        status = 500;
        break;
    }
    const auto id = ensureRequestId(response);
    response.status = status;
    response.set_content("{\"code\":" + std::to_string(status * 100 + 1) + ",\"message\":\"" + message +
                             "\",\"requestId\":\"" + id + "\"}",
                         "application/json; charset=utf-8");
}
