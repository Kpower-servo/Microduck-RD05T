/// @file  canopen.h
/// @brief 经典 CANopen CiA-301 聚合头文件 —— 聚合从站、主站与共享核心。
#ifndef _CANOPEN_H_
#define _CANOPEN_H_

#include "canopen_define.h"
#include "canopen_slave.h"
#include "canopen_master.h"

#if CANOPEN_ENABLE_305
#include "canopen_slave_305.h"
#include "canopen_master_305.h"
#endif
#if CANOPEN_ENABLE_402
#include "canopen_slave_402.h"
#endif
#if CANOPEN_ENABLE_302
#include "canopen_slave_302.h"
#endif
#if CANOPEN_ENABLE_304
#include "canopen_slave_304.h"
#endif
#if CANOPEN_ENABLE_401
#include "canopen_slave_401.h"
#endif
#if CANOPEN_ENABLE_406
#include "canopen_slave_406.h"
#endif

#ifdef __cplusplus
extern "C"
{
#endif

/* ---- 共享核心辅助函数（CANopen 协议族内部使用）---- */

/* SDO 命令字段提取宏 */
#define CANOPEN_SDO_COMMAND_CLASS(command) U8_GET_FIELD((command), 0U, 3U)
#define CANOPEN_SDO_EXPEDITED(command) U8_GET_FIELD((command), 6U, 1U)
#define CANOPEN_SDO_SIZE_INDICATED(command) U8_GET_FIELD((command), 7U, 1U)
#define CANOPEN_SDO_INIT_UNUSED(command) U8_GET_FIELD((command), 4U, 2U)
#define CANOPEN_SDO_SEGMENT_TOGGLE(command) U8_GET_FIELD((command), 3U, 1U)
#define CANOPEN_SDO_SEGMENT_UNUSED(command) U8_GET_FIELD((command), 4U, 3U)
#define CANOPEN_SDO_SEGMENT_LAST(command) U8_GET_FIELD((command), 7U, 1U)
#define CANOPEN_SDO_BLOCK_CRC(command) U8_GET_FIELD((command), 5U, 1U)
#define CANOPEN_SDO_BLOCK_SIZE(command) U8_GET_FIELD((command), 6U, 1U)
#define CANOPEN_SDO_BLOCK_SUBCOMMAND(command) U8_GET_FIELD((command), 6U, 2U)
#define CANOPEN_SDO_BLOCK_END_UNUSED(command) U8_GET_FIELD((command), 3U, 3U)

/* SDO CCS 取值（client command specifier，客户端命令标识符） */
#define CANOPEN_SDO_CCS_DOWNLOAD_SEGMENT 0U
#define CANOPEN_SDO_CCS_DOWNLOAD_INIT    1U
#define CANOPEN_SDO_CCS_UPLOAD_INIT      2U
#define CANOPEN_SDO_CCS_UPLOAD_SEGMENT   3U
#define CANOPEN_SDO_CCS_ABORT            4U
#define CANOPEN_SDO_CCS_BLOCK_UPLOAD     5U
#define CANOPEN_SDO_CCS_BLOCK_DOWNLOAD   6U

/* SDO SCS 取值（server command specifier，服务端命令标识符） */
#define CANOPEN_SDO_SCS_UPLOAD_SEGMENT   0U
#define CANOPEN_SDO_SCS_DOWNLOAD_SEGMENT 1U
#define CANOPEN_SDO_SCS_UPLOAD_INIT      2U
#define CANOPEN_SDO_SCS_DOWNLOAD_INIT    3U
#define CANOPEN_SDO_SCS_ABORT            4U
#define CANOPEN_SDO_SCS_BLOCK_DOWNLOAD   5U
#define CANOPEN_SDO_SCS_BLOCK_UPLOAD     6U

/* SDO abort 命令位 */
#define CANOPEN_SDO_ABORT_COMMAND 0x80U

/* SDO 块传输子命令取值 */
#define CANOPEN_SDO_BLOCK_SUB_END      1U
#define CANOPEN_SDO_BLOCK_SUB_RESPONSE 2U
#define CANOPEN_SDO_BLOCK_SUB_START    3U
#define CANOPEN_SDO_BLOCK_SUB_INIT     0U

/* EMCY 错误码 */
#define CANOPEN_EMCY_ERROR_PROTOCOL        0x8200U
#define CANOPEN_EMCY_ERROR_PDO_LENGTH_LOW  0x8210U
#define CANOPEN_EMCY_ERROR_PDO_LENGTH_HIGH 0x8220U
#define CANOPEN_EMCY_ERROR_SYNC_LENGTH     0x8240U
#define CANOPEN_EMCY_ERROR_HEARTBEAT        0x8130U

/* TIME 对象常量 */
#define CANOPEN_MILLISECONDS_PER_DAY 86400000ULL
#define CANOPEN_TIME_DAY_MAX 0xFFFFULL

uint32_t _canopen_elapsed_add(uint32_t value, uint32_t elapsed);
uint16_t _canopen_crc16(uint16_t crc, const uint8_t *data, uint32_t len);
bool _canopen_standard_cob_id_restricted(uint32_t identifier);
bool _canopen_cob_id_valid(uint32_t cob_id, bool allow_invalid);
bool _canopen_sdo_cob_id_valid(uint32_t cob_id);
bool _canopen_emcy_consumer_valid(uint32_t cob_id);
bool _canopen_cob_id_matches(uint32_t cob_id, const struct canopen_frame *frame);
bool _canopen_sync_cob_id_matches(uint32_t cob_id, const struct canopen_frame *frame);
bool _canopen_time_cob_id_matches(uint32_t cob_id, const struct canopen_frame *frame);
void _canopen_frame_init(struct canopen_frame *frame, uint32_t cob_id, uint8_t dlc, uint8_t rtr);
bool _canopen_frame_envelope_valid(const struct canopen_frame *frame);
error_t _canopen_abort_to_errno(canopen_abort_code_t code);
bool _canopen_pdo_config_valid(const struct canopen_pdo_config *config, bool transmit);
uint8_t _canopen_identity_subindex_count(const struct canopen_identity *identity);
uint32_t _canopen_pdo_mapped_bits(const struct canopen_pdo_channel *pdo);
bool _canopen_pdo_sync_due(struct canopen_pdo_channel *pdo, uint8_t counter, bool counter_wrapped);
void _canopen_pdo_bits_copy(uint8_t *destination, uint32_t destination_offset,
                            const uint8_t *source, uint32_t source_offset, uint32_t bit_length);
bool _canopen_time_decode(const struct canopen_frame *frame, uint64_t *timestamp_ms);
bool _canopen_time_encode(union canopen_payload *payload, uint64_t timestamp_ms);

#ifdef __cplusplus
}
#endif

#endif /* _CANOPEN_H_ */
