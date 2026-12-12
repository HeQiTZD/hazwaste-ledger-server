#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <mysql.h>
#include "HaConfig.h"
#include "HaDatabase.h"
#include "HaBootstrap.h"
#include "HaLogger.h"
#include "HaHttp.h"
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

int main(int argc, char *argv[])
{
    std::unique_ptr<HaLogger> logger;
    bool libraryReady = false;
    int result = EXIT_FAILURE;
    try
    {
        bool bootstrap = false;
        std::string path = "config.ini";
        bool pathSet = false;
        for (int i = 1; i < argc; ++i)
        {
            const std::string argument = argv[i];
            if (argument == "--bootstrap-admin" && !bootstrap)
            {
                bootstrap = true;
            }
            else if (argument.rfind("--", 0) == 0 || pathSet)
            {
                throw std::runtime_error("参数错误：仅接受配置路径和 --bootstrap-admin");
            }
            else
            {
                path = argument;
                pathSet = true;
            }
        }
        auto &config = HaConfig::instance();
        std::string error;
        if (!config.load(path, error))
        {
            throw std::runtime_error(error);
        }
        logger = std::make_unique<HaLogger>(config.server().logDir);
        if (mysql_library_init(0, nullptr, nullptr) != 0)
        {
            throw std::runtime_error("MySQL 客户端库初始化失败");
        }
        libraryReady = true;
        {
            HaMysqlThread mysqlThread;
            HaDatabase database(config.db());
            database.checkSchema();
            logger->write("INFO", "数据库连接及基础结构检查通过");
            if (bootstrap)
            {
                bootstrapAdmin(database);
                try
                {
                    logger->write("INFO", "首个管理员初始化成功");
                }
                catch (const std::exception &)
                {
                    std::cerr << "首个管理员已创建，运行日志写入失败，请勿重复初始化\n";
                }
            }
            else
            {
                httplib::SSLServer server(config.server().certFile.c_str(), config.server().keyFile.c_str());
                if (!server.is_valid())
                {
                    throw std::runtime_error("HTTPS 证书或私钥加载失败");
                }

                server.set_pre_routing_handler([](const httplib::Request &, httplib::Response &response) {
                    ensureRequestId(response);
                    return httplib::Server::HandlerResponse::Unhandled;
                });
                server.set_exception_handler(
                    [&](const httplib::Request &, httplib::Response &response, std::exception_ptr) {
                        // httplib 已设置 500，响应体由错误处理器统一生成。
                        try
                        {
                            logger->write("ERROR", "请求失败 requestId=" + ensureRequestId(response));
                        }
                        catch (...)
                        {
                            std::cerr << "运行日志写入失败\n";
                        }
                    });
                server.set_error_handler([](const httplib::Request &, httplib::Response &response) {
                    httpError(response, response.status);
                });

                // 替换 httplib 默认的地址复用设置，在 bind 前要求独占。
                server.set_socket_options([](SOCKET sock) {
                    const BOOL exclusive = TRUE;
                    if (setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                                   reinterpret_cast<const char *>(&exclusive), sizeof(exclusive)) == SOCKET_ERROR)
                    {
                        const int error = WSAGetLastError();
                        closesocket(sock);
                        throw std::runtime_error("设置端口独占失败，错误码 " + std::to_string(error));
                    }
                });
                server.set_read_timeout(10, 0);
                server.set_write_timeout(10, 0);
                const int port = static_cast<int>(config.server().port);
                if (!server.bind_to_port("0.0.0.0", port))
                {
                    throw std::runtime_error("HTTPS 端口绑定失败，请检查端口占用或权限：" + std::to_string(port));
                }
                logger->write("INFO", "HTTPS 端口绑定成功：" + std::to_string(port));
                if (!server.listen_after_bind())
                {
                    throw std::runtime_error("HTTPS 监听失败");
                }
            }
        }
        result = EXIT_SUCCESS;
    }
    catch (const std::exception &exception)
    {
        std::cerr << "启动或运行失败：" << exception.what() << '\n';
        if (logger)
        {
            try
            {
                logger->write("ERROR", exception.what());
            }
            catch (...)
            {
                std::cerr << "运行日志写入失败\n";
            }
        }
    }

    if (libraryReady)
    {
        mysql_library_end();
    }
    return result;
}
