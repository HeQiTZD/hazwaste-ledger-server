-- ============================================================
-- 危废台账与转移联单管理系统 — 数据库初始化脚本
-- 版本: v1.6 / 2026-12-04
--
-- 执行方式(PowerShell):
--   cmd /c "mysql -u root -p --default-character-set=utf8mb4 < server\scripts\init_db.sql"
--
-- 重要:
--   1. 本脚本会 DROP DATABASE 后重建，重复执行将清空所有数据。
--   2. 仅用于初始化/测试环境；生产环境只执行一次。
--   3. 服务端启动只校验表存在，不自动建表/改表。
-- ============================================================

SET NAMES utf8mb4;
SET time_zone = '+08:00';

DROP DATABASE IF EXISTS hazwaste_ledger;
CREATE DATABASE hazwaste_ledger
  DEFAULT CHARACTER SET utf8mb4
  DEFAULT COLLATE utf8mb4_0900_ai_ci;

USE hazwaste_ledger;

-- ------------------------------------------------------------
-- 1. companies 单位表
-- ------------------------------------------------------------
CREATE TABLE companies (
  id              INT           NOT NULL AUTO_INCREMENT COMMENT '主键',
  company_name    VARCHAR(64)   NOT NULL COMMENT '单位全称',
  company_type    VARCHAR(16)   NOT NULL COMMENT 'producer/transporter/receiver',
  credit_code     VARCHAR(18)   NOT NULL COMMENT '统一社会信用代码，全局唯一',
  contact_person  VARCHAR(32)   NOT NULL COMMENT '单位指定负责人',
  contact_phone   VARCHAR(20)   NOT NULL COMMENT '负责人电话',
  address         VARCHAR(128)  NOT NULL COMMENT '地址',
  status          TINYINT       NOT NULL DEFAULT 1 COMMENT '1 启用 / 0 归档',
  created_at      DATETIME      NOT NULL DEFAULT CURRENT_TIMESTAMP,
  updated_at      DATETIME      NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
  PRIMARY KEY (id),
  UNIQUE KEY uk_companies_credit_code (credit_code),
  CONSTRAINT chk_companies_type   CHECK (company_type IN ('producer','transporter','receiver')),
  CONSTRAINT chk_companies_status CHECK (status IN (0,1))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='单位档案';

-- ------------------------------------------------------------
-- 2. waste_categories 危废类别词典
-- ------------------------------------------------------------
CREATE TABLE waste_categories (
  id           INT           NOT NULL AUTO_INCREMENT COMMENT '主键',
  code         VARCHAR(8)    NOT NULL COMMENT 'HW 代码',
  name         VARCHAR(64)   NOT NULL COMMENT '类别名称',
  danger_props VARCHAR(16)   NOT NULL COMMENT '危险特性',
  remark       VARCHAR(255)  NULL,
  status       TINYINT       NOT NULL DEFAULT 1 COMMENT '1 启用 / 0 归档',
  created_at   DATETIME      NOT NULL DEFAULT CURRENT_TIMESTAMP,
  updated_at   DATETIME      NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
  PRIMARY KEY (id),
  UNIQUE KEY uk_categories_code (code),
  CONSTRAINT chk_categories_status CHECK (status IN (0,1))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='危废类别词典';

-- ------------------------------------------------------------
-- 3. users 用户表
-- ------------------------------------------------------------
CREATE TABLE users (
  id                   INT          NOT NULL AUTO_INCREMENT COMMENT '主键',
  username             VARCHAR(32)  NOT NULL COMMENT '登录名，1~32 字符',
  password_hash        CHAR(64)     NOT NULL COMMENT 'PBKDF2 派生结果十六进制',
  salt                 CHAR(32)     NOT NULL COMMENT '16 字节随机盐十六进制',
  password_algorithm   VARCHAR(32)  NOT NULL DEFAULT 'PBKDF2-HMAC-SHA256',
  password_iterations  INT          NOT NULL COMMENT '迭代次数，至少 310000',
  role                 VARCHAR(16)  NOT NULL COMMENT 'admin/producer/transporter/receiver',
  company_id           INT          NULL COMMENT 'admin 为 NULL，其余角色必填',
  real_name            VARCHAR(32)  NOT NULL,
  status               TINYINT      NOT NULL DEFAULT 1 COMMENT '1 启用 / 0 停用',
  failed_count         INT          NOT NULL DEFAULT 0,
  locked_until         DATETIME     NULL COMMENT '锁定截止时间',
  created_at           DATETIME     NOT NULL DEFAULT CURRENT_TIMESTAMP,
  updated_at           DATETIME     NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
  PRIMARY KEY (id),
  UNIQUE KEY uk_users_username (username),
  KEY idx_users_company (company_id),
  CONSTRAINT fk_users_company FOREIGN KEY (company_id) REFERENCES companies(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT chk_users_role CHECK (role IN ('admin','producer','transporter','receiver')),
  CONSTRAINT chk_users_company CHECK (
    (role = 'admin' AND company_id IS NULL) OR
    (role <> 'admin' AND company_id IS NOT NULL)
  ),
  CONSTRAINT chk_users_status CHECK (status IN (0,1)),
  CONSTRAINT chk_users_iterations CHECK (password_iterations >= 310000)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='用户';

-- ------------------------------------------------------------
-- 4. manifests 转移联单主表
-- ------------------------------------------------------------
CREATE TABLE manifests (
  id                           INT          NOT NULL AUTO_INCREMENT,
  manifest_no                  CHAR(14)     NOT NULL COMMENT 'LDyyyyMMddNNNN，生成后不可改',
  producer_company_id          INT          NOT NULL,
  transporter_company_id       INT          NOT NULL,
  receiver_company_id          INT          NOT NULL,
  producer_name_snapshot       VARCHAR(64)  NOT NULL COMMENT '建单时名称快照',
  producer_contact_snapshot    VARCHAR(32)  NOT NULL,
  producer_phone_snapshot      VARCHAR(20)  NOT NULL,
  transporter_name_snapshot    VARCHAR(64)  NOT NULL,
  transporter_contact_snapshot VARCHAR(32)  NOT NULL,
  transporter_phone_snapshot   VARCHAR(20)  NOT NULL,
  receiver_name_snapshot       VARCHAR(64)  NOT NULL,
  receiver_contact_snapshot    VARCHAR(32)  NOT NULL,
  receiver_phone_snapshot      VARCHAR(20)  NOT NULL,
  status                       VARCHAR(16)  NOT NULL COMMENT 'created/submitted/accepted/in_transit/received/completed/cancelled',
  transfer_date                DATE         NOT NULL,
  vehicle_plate                VARCHAR(16)  NULL COMMENT '起运前必填',
  driver_name                  VARCHAR(32)  NULL COMMENT '起运前必填',
  driver_phone                 VARCHAR(20)  NULL COMMENT '起运前必填',
  remark                       VARCHAR(255) NULL,
  create_user_id               INT          NOT NULL,
  created_at                   DATETIME     NOT NULL DEFAULT CURRENT_TIMESTAMP,
  submit_time                  DATETIME     NULL,
  accept_time                  DATETIME     NULL,
  ship_time                    DATETIME     NULL,
  sign_time                    DATETIME     NULL,
  complete_time                DATETIME     NULL,
  cancel_time                  DATETIME     NULL,
  updated_at                   DATETIME     NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
  PRIMARY KEY (id),
  UNIQUE KEY uk_manifests_no (manifest_no),
  KEY idx_manifests_status_created (status, created_at),
  KEY idx_manifests_producer (producer_company_id, created_at),
  KEY idx_manifests_transporter (transporter_company_id, created_at),
  KEY idx_manifests_receiver (receiver_company_id, created_at),
  CONSTRAINT fk_manifests_producer FOREIGN KEY (producer_company_id) REFERENCES companies(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT fk_manifests_transporter FOREIGN KEY (transporter_company_id) REFERENCES companies(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT fk_manifests_receiver FOREIGN KEY (receiver_company_id) REFERENCES companies(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT fk_manifests_create_user FOREIGN KEY (create_user_id) REFERENCES users(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT chk_manifests_status CHECK (
    status IN ('created','submitted','accepted','in_transit','received','completed','cancelled')
  ),
  CONSTRAINT chk_manifests_driver CHECK (
    status IN ('created','submitted','cancelled') OR
    (vehicle_plate IS NOT NULL AND driver_name IS NOT NULL AND driver_phone IS NOT NULL)
  )
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='转移联单主表';

-- ------------------------------------------------------------
-- 5. waste_ledger 台账表
-- ------------------------------------------------------------
CREATE TABLE waste_ledger (
  id                     INT           NOT NULL AUTO_INCREMENT,
  owner_company_id       INT           NOT NULL COMMENT '台账所属单位',
  ledger_type            VARCHAR(24)   NOT NULL COMMENT 'producer_generation/receiver_inbound',
  source_manifest_id     INT           NULL COMMENT 'receiver_inbound 必填',
  source_manifest_no     CHAR(14)      NULL COMMENT 'receiver_inbound 必填',
  produce_date           DATE          NOT NULL COMMENT '不晚于创建日期',
  process_source         VARCHAR(64)   NOT NULL COMMENT '产生工序/来源；自动入库填“转移接收”',
  waste_name             VARCHAR(64)   NOT NULL,
  category_id            INT           NOT NULL,
  category_code_snapshot VARCHAR(8)    NOT NULL,
  category_name_snapshot VARCHAR(64)   NOT NULL,
  physical_form          VARCHAR(8)    NOT NULL COMMENT '固态/半固态/液态/气态',
  quantity               DECIMAL(12,4) NOT NULL COMMENT '>0',
  quantity_unit          VARCHAR(8)    NOT NULL COMMENT '吨/升',
  remaining_quantity     DECIMAL(12,4) NOT NULL COMMENT '初始=quantity，不得<0',
  disposal_method        VARCHAR(64)   NOT NULL COMMENT '自定义文本',
  storage_location       VARCHAR(64)   NOT NULL,
  status                 VARCHAR(16)   NOT NULL COMMENT 'in_stock/transferred',
  remark                 VARCHAR(255)  NULL,
  created_by             INT           NOT NULL,
  created_at             DATETIME      NOT NULL DEFAULT CURRENT_TIMESTAMP,
  updated_at             DATETIME      NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
  PRIMARY KEY (id),
  UNIQUE KEY uk_ledger_auto_inbound
    (source_manifest_id, waste_name, category_id, physical_form, quantity_unit, disposal_method),
  KEY idx_ledger_owner_type_status (owner_company_id, ledger_type, status),
  KEY idx_ledger_source_manifest (source_manifest_id),
  CONSTRAINT fk_ledger_owner FOREIGN KEY (owner_company_id) REFERENCES companies(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT fk_ledger_source_manifest FOREIGN KEY (source_manifest_id) REFERENCES manifests(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT fk_ledger_category FOREIGN KEY (category_id) REFERENCES waste_categories(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT fk_ledger_created_by FOREIGN KEY (created_by) REFERENCES users(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT chk_ledger_type CHECK (ledger_type IN ('producer_generation','receiver_inbound')),
  CONSTRAINT chk_ledger_form CHECK (physical_form IN ('固态','半固态','液态','气态')),
  CONSTRAINT chk_ledger_unit CHECK (quantity_unit IN ('吨','升')),
  CONSTRAINT chk_ledger_status_enum CHECK (status IN ('in_stock','transferred')),
  CONSTRAINT chk_ledger_quantity CHECK (quantity > 0),
  CONSTRAINT chk_ledger_remaining CHECK (remaining_quantity >= 0 AND remaining_quantity <= quantity),
  CONSTRAINT chk_ledger_status_remaining CHECK (
    (remaining_quantity > 0 AND status = 'in_stock') OR
    (remaining_quantity = 0 AND status = 'transferred')
  ),
  CONSTRAINT chk_ledger_source CHECK (
    (ledger_type = 'producer_generation' AND source_manifest_id IS NULL AND source_manifest_no IS NULL) OR
    (ledger_type = 'receiver_inbound'  AND source_manifest_id IS NOT NULL AND source_manifest_no IS NOT NULL)
  ),
  CONSTRAINT chk_ledger_produce_date CHECK (produce_date <= DATE(created_at))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='危废台账';

-- ------------------------------------------------------------
-- 6. manifest_items 联单明细
-- ------------------------------------------------------------
CREATE TABLE manifest_items (
  id                     INT           NOT NULL AUTO_INCREMENT,
  manifest_id            INT           NOT NULL,
  ledger_id              INT           NOT NULL COMMENT '源产废台账',
  waste_name             VARCHAR(64)   NOT NULL,
  category_id            INT           NOT NULL,
  category_code_snapshot VARCHAR(8)    NOT NULL,
  category_name_snapshot VARCHAR(64)   NOT NULL,
  physical_form          VARCHAR(8)    NOT NULL,
  quantity               DECIMAL(12,4) NOT NULL COMMENT '>0 且不超过源台账余量',
  quantity_unit          VARCHAR(8)    NOT NULL,
  disposal_method        VARCHAR(64)   NOT NULL,
  created_at             DATETIME      NOT NULL DEFAULT CURRENT_TIMESTAMP,
  PRIMARY KEY (id),
  UNIQUE KEY uk_items_manifest_ledger (manifest_id, ledger_id),
  KEY idx_items_ledger (ledger_id),
  CONSTRAINT fk_items_manifest FOREIGN KEY (manifest_id) REFERENCES manifests(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT fk_items_ledger FOREIGN KEY (ledger_id) REFERENCES waste_ledger(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT fk_items_category FOREIGN KEY (category_id) REFERENCES waste_categories(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT chk_items_quantity CHECK (quantity > 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='联单明细';

-- ------------------------------------------------------------
-- 7. operation_logs 操作日志
-- ------------------------------------------------------------
CREATE TABLE operation_logs (
  id                 BIGINT       NOT NULL AUTO_INCREMENT,
  user_id            INT          NULL COMMENT '登录失败且用户名不存在时为 NULL',
  attempted_username VARCHAR(32)  NULL,
  username           VARCHAR(32)  NULL COMMENT '操作时用户名快照',
  role               VARCHAR(16)  NULL COMMENT '操作时角色快照',
  action             VARCHAR(32)  NOT NULL,
  object_type        VARCHAR(32)  NULL COMMENT 'user/company/category/ledger/manifest',
  object_id          VARCHAR(64)  NULL,
  result             VARCHAR(16)  NOT NULL COMMENT 'success/failure',
  detail             VARCHAR(255) NOT NULL COMMENT '不含密码、token、口令',
  request_id         VARCHAR(64)  NOT NULL,
  created_at         DATETIME     NOT NULL DEFAULT CURRENT_TIMESTAMP,
  PRIMARY KEY (id),
  KEY idx_logs_created (created_at),
  KEY idx_logs_user_created (user_id, created_at),
  CONSTRAINT fk_logs_user FOREIGN KEY (user_id) REFERENCES users(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT chk_logs_result CHECK (result IN ('success','failure'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='操作日志';

-- ------------------------------------------------------------
-- 8. idempotency_records 幂等请求表
-- ------------------------------------------------------------
CREATE TABLE idempotency_records (
  id              BIGINT      NOT NULL AUTO_INCREMENT,
  user_id         INT         NOT NULL,
  request_key     VARCHAR(64) NOT NULL COMMENT '客户端 Idempotency-Key',
  request_hash    CHAR(64)    NOT NULL COMMENT '方法+路径+请求体摘要',
  method          VARCHAR(16) NOT NULL,
  path            VARCHAR(128) NOT NULL,
  state           VARCHAR(16) NOT NULL COMMENT 'processing/completed',
  response_status INT         NULL,
  response_body   MEDIUMTEXT  NULL,
  created_at      DATETIME    NOT NULL DEFAULT CURRENT_TIMESTAMP,
  updated_at      DATETIME    NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
  PRIMARY KEY (id),
  UNIQUE KEY uk_idem_user_key (user_id, request_key),
  CONSTRAINT fk_idem_user FOREIGN KEY (user_id) REFERENCES users(id)
    ON DELETE RESTRICT ON UPDATE RESTRICT,
  CONSTRAINT chk_idem_state CHECK (state IN ('processing','completed'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='幂等请求';

-- ------------------------------------------------------------
-- 9. manifest_daily_sequences 联单日流水
-- ------------------------------------------------------------
CREATE TABLE manifest_daily_sequences (
  seq_date   DATE     NOT NULL,
  `last_value` INT    NOT NULL DEFAULT 0 COMMENT '已分配最大流水，0~9999',
  updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
  PRIMARY KEY (seq_date),
  CONSTRAINT chk_seq_range CHECK (`last_value` BETWEEN 0 AND 9999)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='联单日流水';

-- ------------------------------------------------------------
-- 完成
-- ------------------------------------------------------------
SELECT 'init_db.sql executed successfully' AS result;
