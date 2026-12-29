/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Wire contract between Sm8750Bluetooth (kern_ctl) and userland erhai-bt-coproc. */
#pragma once
#include <stdint.h>

#define ERHAI_BT_COPROC_CONTROL             "org.erhai.driver.Sm8750Bluetooth.coproc"
#define ERHAI_BT_COPROC_ADV_HANDLE          0x0fu
#define ERHAI_BT_COPROC_HOST_MAX_ADV_SETS   15u
#define ERHAI_BT_COPROC_RESERVED_LE_CREDITS 2u
#define ERHAI_BT_COPROC_NO_HANDLE           0xffffu
#define ERHAI_BT_COPROC_MAX_PAYLOAD         1028u
#define ERHAI_BT_COPROC_IPC_PORT            19444u

enum erhai_bt_coproc_msg_type {
  /* Kernel -> Userland */
  ERHAI_BT_COPROC_MSG_STATE     = 0x01u,
  ERHAI_BT_COPROC_MSG_H4_EVT    = 0x02u,
  ERHAI_BT_COPROC_MSG_H4_ACL    = 0x03u,

  /* Userland -> Kernel */
  ERHAI_BT_COPROC_MSG_QUERY     = 0x10u,
  ERHAI_BT_COPROC_MSG_H4_CMD    = 0x11u,
  ERHAI_BT_COPROC_MSG_H4_ACL_TX = 0x12u,
};

struct __attribute__((packed)) erhai_bt_coproc_hdr {
  uint8_t  type;
  uint8_t  flags;
  uint16_t payload_len;
};

struct __attribute__((packed)) erhai_bt_coproc_state {
  uint8_t  radio_ready;
  uint8_t  connected;
  uint16_t conn_handle;
  uint8_t  peer_addr_type;
  uint8_t  peer_addr[6];
  uint8_t  credits_avail;
  uint32_t adv_reset_seq;
};
