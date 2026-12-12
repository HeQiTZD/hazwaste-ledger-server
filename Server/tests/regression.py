"""Run from a private local test directory with config.test.ini and cert/."""

import configparser
import datetime
import hashlib
import http.client
import json
import msvcrt
import os
import ssl
import subprocess
import tempfile
import threading
import time
import unittest
import uuid
from pathlib import Path

import winpty

BIN = Path(
    os.environ.get("HA_BIN", Path(__file__).resolve().parents[1] / "out/review")
).resolve()
SERVER = str(BIN / "hazwaste_server.exe")
MYSQL = os.environ.get("HA_MYSQL", "C:/MySql/mysql-8.4.8-winx64/bin/mysql.exe")


class Regression(unittest.TestCase):
    def setUp(self):
        self.cfg = configparser.ConfigParser(interpolation=None)
        self.cfg.optionxform = str
        self.cfg.read("config.test.ini", encoding="utf-8-sig")
        self.db = self.cfg["mysql"]
        self.assertEqual(self.db["host"], "127.0.0.1")
        self.assertRegex(self.db["database"], r"^[a-zA-Z0-9_]+$")
        temp = tempfile.TemporaryDirectory(dir=".")
        self.addCleanup(temp.cleanup)
        self.directory = Path(temp.name)
        self.ini = self.directory / "local.ini"
        self.cfg["server"]["logDir"] = str(self.directory)
        self.log = self.directory / (
            datetime.datetime.now(datetime.UTC).astimezone().date().isoformat() + ".log"
        )

    def save(self):
        with self.ini.open("w", encoding="utf8") as stream:
            self.cfg.write(stream, space_around_delimiters=False)

    def sql(self, query):
        return (
            subprocess.check_output(
                [
                    MYSQL,
                    "--no-defaults",
                    "--host=127.0.0.1",
                    "--port=" + self.db["port"],
                    "--user=" + self.db["user"],
                    "-BN",
                    "-e",
                    query,
                ],
                env=dict(os.environ, MYSQL_PWD=self.db["password"]),
                timeout=15,
            )
            .decode()
            .strip()
        )

    def reject(self, reason, *args):
        self.save()
        result = subprocess.run(
            [SERVER, str(self.ini), *args], capture_output=True, timeout=12, check=False
        )
        self.assertEqual(result.returncode, 1)
        self.assertIn(reason, result.stderr.decode("utf8", "replace"))

    def test_pool(self):
        subprocess.run([BIN / "db_check.exe"], timeout=30, check=True)

    def test_failures(self):
        for section, key, value, expected in [
            ("mysql", "password", uuid.uuid4().hex, "1045"),
            ("mysql", "port", "1", "2003"),
            ("server", "certFile", "missing.crt", "证书或私钥"),
            ("server", "keyFile", str(self.ini), "证书或私钥"),
            ("server", "logDir", str(self.ini), "create_directories"),
        ]:
            with self.subTest(key=key):
                original = self.cfg[section][key]
                self.cfg[section][key] = value
                try:
                    self.reject(expected)
                finally:
                    self.cfg[section][key] = original
        self.log.chmod(0o444)
        try:
            self.reject("日志文件无法打开")
        finally:
            self.log.chmod(0o666)
        with self.log.open("r+b") as stream:
            stream.seek(0, 2)
            msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 4096)
            self.reject("日志写入文件失败")

    def test_https(self):
        self.save()
        ctx = ssl.create_default_context(cafile="cert/ca.crt")
        ctx.verify_flags |= ssl.VERIFY_X509_STRICT
        ids = set()
        for restart in range(2):
            process = subprocess.Popen([SERVER, str(self.ini)])
            try:
                for _ in range(100):
                    self.assertIsNone(process.poll())
                    if (
                        self.log.exists()
                        and self.log.read_text("utf8").count("端口绑定成功") > restart
                    ):
                        break
                    time.sleep(0.05)
                else:
                    self.fail("服务启动超时")
                self.reject("端口绑定失败")
                for host, path, status in [
                    ("127.0.0.1", "/unknown", 404),
                    ("localhost", "/" + 9000 * "a", 414),
                ]:
                    c = http.client.HTTPSConnection(
                        host, int(self.cfg["server"]["port"]), context=ctx, timeout=4
                    )
                    try:
                        c.request("GET", path)
                        r = c.getresponse()
                        self.assertEqual(r.status, status)
                        rid = r.getheader("X-Request-Id")
                        self.assertEqual(uuid.UUID(rid).version, 4)
                        self.assertNotIn(rid, ids)
                        ids.add(rid)
                        self.assertEqual(
                            json.loads(r.read()),
                            {
                                "code": status * 100 + 1,
                                "message": "对象不存在"
                                if status == 404
                                else "请求地址过长",
                                "requestId": rid,
                            },
                        )
                    finally:
                        c.close()
            finally:
                process.terminate()
                process.wait(timeout=5)

    def bootstrap(self, n, m):
        self.save()
        p = winpty.PtyProcess.spawn(
            [SERVER, str(self.ini), "--bootstrap-admin"], backend=1
        )
        output = []

        def read():
            try:
                while True:
                    output.append(p.read(4096))
            except (EOFError, OSError):
                return

        reader = threading.Thread(target=read, daemon=True)
        reader.start()
        password = "汉" * n
        try:
            for prompt, value in zip(
                ["用户名", "姓名", "密码", "再次输入"],
                ["tester", "张三", password, "汉" * m],
            ):
                deadline = time.monotonic() + 10
                while prompt not in "".join(output):
                    self.assertTrue(p.isalive(), prompt)
                    self.assertLess(time.monotonic(), deadline, prompt)
                    time.sleep(0.05)
                if prompt == "用户名":
                    if n == m == 8:
                        self.reject("管理员初始化锁获取失败", "--bootstrap-admin")
                    elif n == 128:
                        self.log.chmod(0o444)
                p.write(value + "\r")
            deadline = time.monotonic() + 10
            while p.isalive():
                self.assertLess(time.monotonic(), deadline)
                time.sleep(0.05)
            reader.join(1)
            self.assertNotIn(password, "".join(output))
            self.assertEqual(p.exitstatus, 0 if n == m and 8 <= n <= 128 else 1)
        finally:
            if self.log.exists():
                self.log.chmod(0o666)
            p.close(force=True)
            # pywinpty 在子进程已经退出时可能跳过读取套接字的清理。
            for name in ("fileobj", "_server"):
                sock = getattr(p, name, None)
                if sock is not None:
                    sock.close()
            reader.join(1)

    def test_admin(self):
        source = self.db["database"]
        db = "ha_check_" + uuid.uuid4().hex[:12]
        self.sql("CREATE DATABASE " + db + " CHARACTER SET utf8mb4")
        self.addCleanup(self.sql, "DROP DATABASE " + db)
        self.db["database"] = db
        tables = self.sql("SHOW TABLES FROM " + source).splitlines()
        self.assertEqual(len(tables), 9)

        def clone(t):
            self.assertRegex(t, r"^[a-zA-Z0-9_]+$")
            self.sql(f"CREATE TABLE {db}.{t} LIKE {source}.{t}")

        for t in tables:
            if t != "operation_logs":
                clone(t)
        self.reject("表缺失或引擎/字符集不符：operation_logs", "--bootstrap-admin")
        clone("operation_logs")
        self.sql(f"ALTER TABLE {db}.operation_logs DROP COLUMN detail")
        self.reject("operation_logs，数据库操作失败，错误码 1054", "--bootstrap-admin")
        self.sql(
            f"ALTER TABLE {db}.operation_logs ADD COLUMN detail TEXT; ALTER TABLE {db}.users MODIFY password_hash CHAR(63)"
        )
        self.reject("用户密码字段类型不符", "--bootstrap-admin")
        self.sql(f"ALTER TABLE {db}.users MODIFY password_hash CHAR(64)")
        query = f"SELECT role,company_id,password_algorithm,password_iterations,password_hash,salt FROM {db}.users"
        for n, m in [(7, 7), (129, 129), (8, 9), (8, 8), (128, 128)]:
            self.bootstrap(n, m)
            row = self.sql(query)
            if n != m or not 8 <= n <= 128:
                self.assertFalse(row)
                continue
            role, company, alg, it, digest, salt = row.split()
            self.assertEqual(
                (role, company, alg, it, len(salt)),
                ("admin", "NULL", "PBKDF2-HMAC-SHA256", "310000", 32),
            )
            self.assertEqual(
                digest,
                hashlib.pbkdf2_hmac(
                    "sha256", ("汉" * n).encode(), bytes.fromhex(salt), 310000
                ).hex(),
            )
            self.reject("users 非空", "--bootstrap-admin")
            self.assertEqual(self.sql(query), row)
            self.sql(f"DELETE FROM {db}.users")


if __name__ == "__main__":
    unittest.main(verbosity=2)
