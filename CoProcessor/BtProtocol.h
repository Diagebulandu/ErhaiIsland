/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* BLE HCI / Extended Advertising / L2CAP / SMP Peripheral Engine for erhai-bt-coproc. */
#ifndef ERHAI_BT_PROTOCOL_H
#define ERHAI_BT_PROTOCOL_H

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ErhaiBtCoprocWire.h"
#include "BtCrypto.h"
#include "BtGatt.h"

#define BT_DEFAULT_STATE_FILE "/var/db/erhai-bt-coproc.dat"
#define BT_STORE_MAGIC        0x3130435442485245ULL /* "ERHBTC01" LE */
#define BT_STORE_VERSION      3u
#define BT_MAX_BONDS          8u

/* Fixed L2CAP CIDs */
enum {
  BT_L2CAP_CID_ATT = 0x0004u,
  BT_L2CAP_CID_SIG = 0x0005u,
  BT_L2CAP_CID_SMP = 0x0006u,
};

/* SMP Command Codes (Core Spec Vol 3 Part H 3.3) */
enum {
  BT_SMP_CMD_PAIRING_REQ     = 0x01u,
  BT_SMP_CMD_PAIRING_RSP     = 0x02u,
  BT_SMP_CMD_PAIRING_CONFIRM = 0x03u,
  BT_SMP_CMD_PAIRING_RANDOM  = 0x04u,
  BT_SMP_CMD_PAIRING_FAILED  = 0x05u,
  BT_SMP_CMD_ENCRYPT_INFO    = 0x06u,
  BT_SMP_CMD_MASTER_IDENT    = 0x07u,
  BT_SMP_CMD_IDENT_INFO      = 0x08u,
  BT_SMP_CMD_IDENT_ADDR_INFO = 0x09u,
  BT_SMP_CMD_SECURITY_REQ    = 0x0bu,
  BT_SMP_CMD_PUBLIC_KEY      = 0x0cu,
  BT_SMP_CMD_DHKEY_CHECK     = 0x0du,
};

/* SMP Failure Reasons */
enum {
  BT_SMP_ERR_CONFIRM_FAILED    = 0x04u,
  BT_SMP_ERR_PAIRING_NOT_SUPP  = 0x05u,
  BT_SMP_ERR_ENC_KEY_SIZE      = 0x06u,
  BT_SMP_ERR_CMD_NOT_SUPP      = 0x07u,
  BT_SMP_ERR_UNSPECIFIED       = 0x08u,
  BT_SMP_ERR_DHKEY_CHECK       = 0x0cu,
  BT_SMP_ERR_INVALID_PARAMS    = 0x0du,
};

struct __attribute__((packed)) bt_bond_entry {
  uint8_t  valid;
  uint8_t  is_sc;
  uint8_t  key_size;
  uint8_t  hid_cccd_mask;
  uint8_t  peer_addr_type;
  uint8_t  peer_addr_le[6];
  uint8_t  has_id_addr;
  uint8_t  id_addr_type;
  uint8_t  id_addr_le[6];
  uint8_t  has_irk;
  uint8_t  peer_irk_le[16];
  uint8_t  ltk_le[16];
  uint16_t ediv;
  uint8_t  rand_val[8];
  uint32_t seq;
};

struct __attribute__((packed)) bt_persisted_store {
  uint64_t magic;
  uint32_t version;
  uint32_t next_seq;
  uint8_t  local_addr_le[6]; /* Static random MAC: addr_le[5] = 0xC0 (top 2 bits 0b11) */
  uint8_t  local_irk_le[16];
  uint8_t  local_legacy_ltk_le[16];
  uint16_t local_legacy_ediv;
  uint8_t  local_legacy_rand[8];
  struct bt_bond_entry bonds[BT_MAX_BONDS];
};

enum bt_smp_state {
  BT_SMP_IDLE = 0,
  BT_SMP_SC_WAIT_PUBKEY,
  BT_SMP_SC_WAIT_RANDOM,
  BT_SMP_SC_WAIT_DHKEY_CHECK,
  BT_SMP_LEG_WAIT_CONFIRM,
  BT_SMP_LEG_WAIT_RANDOM,
  BT_SMP_WAIT_ENCRYPT,
  BT_SMP_PHASE3_RX,
};

struct bt_smp_session {
  enum bt_smp_state state;
  bool     use_sc;
  bool     do_bond;
  uint8_t  preq[7];
  uint8_t  pres[7];

  /* LE Secure Connections */
  uint8_t  priv_b_be[32];
  uint8_t  pkb_be[64];
  uint8_t  pka_be[64];
  uint8_t  dhkey_be[32];
  uint8_t  na_be[16];
  uint8_t  nb_be[16];
  uint8_t  mackey_be[16];
  uint8_t  derived_ltk_le[16];
  bool     has_sc_ltk;

  /* LE Legacy Pairing */
  uint8_t  ca_le[16];
  uint8_t  srand_le[16];
  uint8_t  stk_le[16];
  bool     has_stk;

  uint8_t  await_init_kdist;
};

#define BT_HCI_CMD_Q_CAP 16u
#define BT_ACL_TX_Q_CAP  64u

struct bt_hci_cmd_item {
  uint16_t opcode;
  uint8_t  plen;
  uint8_t  params[64];
};

struct bt_acl_frag_item {
  uint8_t  pb_flag; /* 0x00 start (Host->Controller LE non-auto-flush), 0x01 continuing */
  uint16_t len;
  uint8_t  data[251];
};

typedef int (*bt_wire_tx_fn)(void *user, uint8_t msg_type, const uint8_t *payload, uint16_t payload_len);
typedef void (*bt_ble_state_fn)(void *user);

struct bt_proto_ctx {
  char     state_path[512];
  bool     persist_enabled;
  bool     use_h4_prefix;
  struct bt_persisted_store store;

  /* Live kernel/controller state */
  bool     radio_ready;
  bool     advertising;
  bool     adv_configured;
  bool     adv_need_2035_replay;
  uint32_t last_adv_reset_seq;

  bool     connected;
  bool     encrypted;
  uint16_t conn_handle;
  uint8_t  peer_addr_type;
  uint8_t  peer_addr_le[6];
  uint8_t  ota_peer_type;
  uint8_t  ota_peer_addr_le[6];
  uint8_t  ota_local_type;
  uint8_t  ota_local_addr_le[6];
  bool     peer_is_resolved_id;
  uint8_t  last_disc_reason;
  uint8_t  last_smp_err;
  bool     gatt_disc_pending;
  uint64_t gatt_disc_due_ms;
  uint8_t  credits_avail;
  uint8_t  max_credits_seen;
  uint16_t acl_tx_mtu;
  int      active_bond_idx;

  /* Timers */
  uint64_t now_ms;
  uint64_t security_req_due_ms;
  bool     security_req_sent;
  bool     conn_param_req_sent;
  uint8_t  l2cap_sig_ident;

  /* HCI Command Queue */
  struct bt_hci_cmd_item cmd_q[BT_HCI_CMD_Q_CAP];
  uint8_t  cmd_q_head;
  uint8_t  cmd_q_count;
  bool     cmd_inflight;
  uint16_t inflight_opcode;
  uint64_t inflight_sent_ms;

  /* Credit-gated ACL TX fragment queue */
  struct bt_acl_frag_item acl_q[BT_ACL_TX_Q_CAP];
  uint8_t  acl_q_head;
  uint8_t  acl_q_count;

  /* Incoming ACL -> L2CAP reassembly */
  uint8_t  rx_l2cap_buf[1024];
  size_t   rx_l2cap_have;
  size_t   rx_l2cap_need;
  bool     rx_l2cap_active;

  struct bt_smp_session smp;
  struct bt_gatt_ctx    gatt;

  void           *cb_user;
  bt_wire_tx_fn   wire_tx;
  bt_ble_state_fn on_ble_state;
};

static inline void bt_format_addr_colon(const uint8_t addr_le[6], char out[18])
{
  snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
           addr_le[5], addr_le[4], addr_le[3], addr_le[2], addr_le[1], addr_le[0]);
}

/* ------------------------------------------------------------------------- Persistent Store */
static inline void bt_store_init_defaults(struct bt_persisted_store *s)
{
  memset(s, 0, sizeof *s);
  s->magic    = BT_STORE_MAGIC;
  s->version  = BT_STORE_VERSION;
  s->next_seq = 1u;

  uint8_t rnd[3] = {0x41u, 0x72u, 0x19u};
  for (int tries = 0; tries < 8; tries++) {
    if (bt_random_bytes(rnd, 3) && (rnd[0] | rnd[1] | rnd[2]) != 0u &&
        (rnd[0] & rnd[1] & rnd[2]) != 0xffu) break;
  }
  /* Static Random BLE MAC C0:E2:48:xx:xx:xx (MSB top 2 bits == 0b11 per Core Spec Vol 6 Part B 1.3.2.1) */
  s->local_addr_le[0] = rnd[0];
  s->local_addr_le[1] = rnd[1];
  s->local_addr_le[2] = rnd[2];
  s->local_addr_le[3] = 0x48u;
  s->local_addr_le[4] = 0xe2u;
  s->local_addr_le[5] = 0xc0u;

  bt_random_bytes(s->local_irk_le, 16);
  bt_random_bytes(s->local_legacy_ltk_le, 16);
  bt_random_bytes(s->local_legacy_rand, 8);
  uint8_t eb[2] = {0x21u, 0x43u};
  bt_random_bytes(eb, 2);
  s->local_legacy_ediv = (uint16_t)(bt_get_le16(eb) | 0x0001u);
}

static inline void bt_proto_save_store(struct bt_proto_ctx *p)
{
  if (!p->persist_enabled || p->state_path[0] == '\0') return;
  char tmp_path[540];
  snprintf(tmp_path, sizeof tmp_path, "%s.tmp", p->state_path);
  int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (fd < 0) return;
  const uint8_t *buf = (const uint8_t *)&p->store;
  size_t total = sizeof p->store, off = 0;
  while (off < total) {
    ssize_t n = write(fd, buf + off, total - off);
    if (n <= 0) { close(fd); unlink(tmp_path); return; }
    off += (size_t)n;
  }
  (void)fsync(fd);
  close(fd);
  (void)rename(tmp_path, p->state_path);
}

static inline void bt_proto_load_store(struct bt_proto_ctx *p)
{
  bt_store_init_defaults(&p->store);
  if (!p->persist_enabled || p->state_path[0] == '\0') return;
  int fd = open(p->state_path, O_RDONLY);
  if (fd < 0) {
    bt_proto_save_store(p);
    return;
  }
  struct bt_persisted_store disk;
  ssize_t n = read(fd, &disk, sizeof disk);
  close(fd);
  if (n == (ssize_t)sizeof(disk) && disk.magic == BT_STORE_MAGIC && disk.version == BT_STORE_VERSION &&
      (disk.local_addr_le[5] & 0xc0u) == 0xc0u) {
    p->store = disk;
  } else {
    bt_proto_save_store(p);
  }
}

static inline int bt_proto_find_bond(const struct bt_proto_ctx *p, uint8_t addr_type, const uint8_t addr_le[6])
{
  int best = -1;
  uint32_t best_seq = 0;
  for (int i = 0; i < (int)BT_MAX_BONDS; i++) {
    const struct bt_bond_entry *b = &p->store.bonds[i];
    if (!b->valid) continue;
    bool match = false;
    if (b->peer_addr_type == (addr_type & 1u) && memcmp(b->peer_addr_le, addr_le, 6) == 0) match = true;
    if (!match && b->has_id_addr && b->id_addr_type == (addr_type & 1u) &&
        memcmp(b->id_addr_le, addr_le, 6) == 0) match = true;
    if (!match && b->has_irk && (addr_type & 1u) == 1u &&
        bt_smp_verify_rpa_le(b->peer_irk_le, addr_le)) match = true;
    if (match && (best < 0 || b->seq >= best_seq)) {
      best = i;
      best_seq = b->seq;
    }
  }
  return best;
}

static inline bool bt_proto_any_bond(const struct bt_proto_ctx *p)
{
  for (size_t i = 0; i < BT_MAX_BONDS; i++)
    if (p->store.bonds[i].valid) return true;
  return false;
}

static inline int bt_proto_alloc_bond(struct bt_proto_ctx *p, uint8_t addr_type, const uint8_t addr_le[6])
{
  int idx = bt_proto_find_bond(p, addr_type, addr_le);
  if (idx >= 0) return idx;
  int oldest = 0;
  uint32_t oldest_seq = UINT32_MAX;
  for (int i = 0; i < (int)BT_MAX_BONDS; i++) {
    if (!p->store.bonds[i].valid) return i;
    if (p->store.bonds[i].seq < oldest_seq) {
      oldest_seq = p->store.bonds[i].seq;
      oldest = i;
    }
  }
  memset(&p->store.bonds[oldest], 0, sizeof p->store.bonds[oldest]);
  return oldest;
}

/* ------------------------------------------------------------------------- Serialized HCI Command Queue */
static inline void bt_proto_pump_hci_cmds(struct bt_proto_ctx *p)
{
  if (p->cmd_inflight || p->cmd_q_count == 0u || !p->wire_tx) return;
  const struct bt_hci_cmd_item *it = &p->cmd_q[p->cmd_q_head];
  uint8_t frame[72];
  size_t flen = 0;
  if (p->use_h4_prefix) frame[flen++] = 0x01u; /* H4 Command indicator */
  bt_put_le16(frame + flen, it->opcode);
  frame[flen + 2] = it->plen;
  if (it->plen) memcpy(frame + flen + 3, it->params, it->plen);
  flen += 3u + it->plen;

  p->cmd_inflight     = true;
  p->inflight_opcode  = it->opcode;
  p->inflight_sent_ms = p->now_ms;
  p->cmd_q_head       = (uint8_t)((p->cmd_q_head + 1u) % BT_HCI_CMD_Q_CAP);
  p->cmd_q_count--;

  if (p->wire_tx(p->cb_user, ERHAI_BT_COPROC_MSG_H4_CMD, frame, (uint16_t)flen) != 0) {
    p->cmd_inflight = false;
  }
}

static inline bool bt_proto_enqueue_hci_cmd(struct bt_proto_ctx *p, uint16_t opcode,
                                            const uint8_t *params, uint8_t plen, bool front)
{
  if (plen > sizeof(p->cmd_q[0].params) || p->cmd_q_count >= BT_HCI_CMD_Q_CAP) return false;
  uint8_t idx;
  if (front) {
    p->cmd_q_head = (uint8_t)((p->cmd_q_head + BT_HCI_CMD_Q_CAP - 1u) % BT_HCI_CMD_Q_CAP);
    idx = p->cmd_q_head;
  } else {
    idx = (uint8_t)((p->cmd_q_head + p->cmd_q_count) % BT_HCI_CMD_Q_CAP);
  }
  p->cmd_q[idx].opcode = opcode;
  p->cmd_q[idx].plen   = plen;
  if (plen && params) memcpy(p->cmd_q[idx].params, params, plen);
  p->cmd_q_count++;
  bt_proto_pump_hci_cmds(p);
  return true;
}

/* ------------------------------------------------------------------------- BLE Extended Advertising (Adv_Handle = 0x0f) */
static inline void bt_proto_enqueue_set_rand_addr(struct bt_proto_ctx *p, bool front)
{
  uint8_t prm[7];
  prm[0] = ERHAI_BT_COPROC_ADV_HANDLE;
  memcpy(prm + 1, p->store.local_addr_le, 6);
  bt_proto_enqueue_hci_cmd(p, 0x2035u, prm, sizeof prm, front);
}

static inline void bt_proto_configure_advertising(struct bt_proto_ctx *p)
{
  if (!p->radio_ready || p->connected) return;

  p->adv_configured       = true;
  p->adv_need_2035_replay = false;

  /* 1) 0x2035 LE_Set_Advertising_Set_Random_Address (Handle=0x0f, C0:E2:48:xx:xx:xx) */
  bt_proto_enqueue_set_rand_addr(p, false);

  /* 2) 0x2036 LE_Set_Extended_Advertising_Parameters:
   *    Handle=0x0f, Props=0x0013 (Connectable | Scannable | Legacy ADV_IND PDUs for iOS Settings -> Bluetooth!),
   *    Interval=0x000040..0x000060 (40-60ms), ChanMap=0x07, OwnAddrType=0x01 (Random), TxPower=0x7f, PHY=1M/1M.
   */
  uint8_t p2036[25];
  memset(p2036, 0, sizeof p2036);
  p2036[0]  = ERHAI_BT_COPROC_ADV_HANDLE;
  bt_put_le16(p2036 + 1, 0x0013u);
  p2036[3]  = 0x40u; p2036[4] = 0x00u; p2036[5] = 0x00u; /* Interval_Min = 0x000040 */
  p2036[6]  = 0x60u; p2036[7] = 0x00u; p2036[8] = 0x00u; /* Interval_Max = 0x000060 */
  p2036[9]  = 0x07u; /* Channel_Map = 37,38,39 */
  p2036[10] = 0x01u; /* Own_Address_Type = Random */
  p2036[18] = 0x00u; /* Filter_Policy = Allow All */
  p2036[19] = 0x7fu; /* Tx_Power = Host has no preference */
  p2036[20] = 0x01u; /* Primary_PHY = LE 1M */
  p2036[21] = 0x00u; /* Secondary_Max_Skip = 0 */
  p2036[22] = 0x01u; /* Secondary_PHY = LE 1M */
  p2036[23] = 0x00u; /* Advertising_SID = 0 */
  p2036[24] = 0x00u; /* Scan_Request_Notification_Enable = 0 */
  bt_proto_enqueue_hci_cmd(p, 0x2036u, p2036, sizeof p2036, false);

  /* 3) 0x2037 LE_Set_Extended_Advertising_Data (31 bytes exact <= 31-byte Legacy ADV_IND limit!):
   *    - Flags (0x01): 0x06 (LE General Discoverable | BR/EDR Not Supported)
   *    - Appearance (0x19): 0x03C1 (HID Keyboard/Combo)
   *    - 16-bit Service UUIDs (0x02): 0x1812 (HID), 0x180F (Battery)
   *    - 128-bit Service Solicitation (0x15): ANCS 7905F431-B5CE-4E99-A40F-4B1E122D00D0
   */
  static const uint8_t kAdvPayload[31] = {
    0x02u, 0x01u, 0x06u,
    0x03u, 0x19u, 0xc2u, 0x03u,
    0x05u, 0x02u, 0x12u, 0x18u, 0x0fu, 0x18u,
    0x11u, 0x15u,
    0xd0u, 0x00u, 0x2du, 0x12u, 0x1eu, 0x4bu, 0x0fu, 0xa4u,
    0x99u, 0x4eu, 0xceu, 0xb5u, 0x31u, 0xf4u, 0x05u, 0x79u
  };
  uint8_t p2037[4 + sizeof kAdvPayload];
  p2037[0] = ERHAI_BT_COPROC_ADV_HANDLE;
  p2037[1] = 0x03u; /* Complete data */
  p2037[2] = 0x01u; /* Do not fragment */
  p2037[3] = (uint8_t)sizeof(kAdvPayload);
  memcpy(p2037 + 4, kAdvPayload, sizeof kAdvPayload);
  bt_proto_enqueue_hci_cmd(p, 0x2037u, p2037, sizeof p2037, false);

  /* 4) 0x2038 LE_Set_Extended_Scan_Response_Data (26 bytes <= 31-byte Legacy SCAN_RSP limit!):
   *    - Complete Local Name (0x09): "Erhai Continuity"
   *    - Complete 16-bit Service UUIDs (0x03): 0x1812 (HID), 0x180F (Battery), 0x180A (DIS)
   */
  static const uint8_t kScanRspPayload[26] = {
    0x11u, 0x09u,
    'E','r','h','a','i',' ','C','o','n','t','i','n','u','i','t','y',
    0x07u, 0x03u, 0x12u, 0x18u, 0x0fu, 0x18u, 0x0au, 0x18u
  };
  uint8_t p2038[4 + sizeof kScanRspPayload];
  p2038[0] = ERHAI_BT_COPROC_ADV_HANDLE;
  p2038[1] = 0x03u;
  p2038[2] = 0x01u;
  p2038[3] = (uint8_t)sizeof(kScanRspPayload);
  memcpy(p2038 + 4, kScanRspPayload, sizeof kScanRspPayload);
  bt_proto_enqueue_hci_cmd(p, 0x2038u, p2038, sizeof p2038, false);

  /* 5) 0x2039 LE_Set_Extended_Advertising_Enable (Enable=1, Num_Sets=1, Handle=0x0f, Duration=0, MaxEvents=0) */
  uint8_t p2039[6] = { 0x01u, 0x01u, ERHAI_BT_COPROC_ADV_HANDLE, 0x00u, 0x00u, 0x00u };
  bt_proto_enqueue_hci_cmd(p, 0x2039u, p2039, sizeof p2039, false);
}

/* ------------------------------------------------------------------------- Credit-Gated ACL TX & L2CAP Framing */
static inline void bt_proto_pump_acl_tx(struct bt_proto_ctx *p)
{
  if (!p->connected || p->conn_handle == ERHAI_BT_COPROC_NO_HANDLE || !p->wire_tx) return;
  while (p->credits_avail > 0u && p->acl_q_count > 0u) {
    const struct bt_acl_frag_item *it = &p->acl_q[p->acl_q_head];
    uint8_t frame[260];
    size_t flen = 0;
    if (p->use_h4_prefix) frame[flen++] = 0x02u; /* H4 ACL indicator */
    uint16_t hf = (uint16_t)((p->conn_handle & 0x0fffu) | ((uint16_t)(it->pb_flag & 0x03u) << 12));
    bt_put_le16(frame + flen,     hf);
    bt_put_le16(frame + flen + 2, it->len);
    if (it->len) memcpy(frame + flen + 4, it->data, it->len);
    flen += 4u + it->len;

    int rc = p->wire_tx(p->cb_user, ERHAI_BT_COPROC_MSG_H4_ACL_TX, frame, (uint16_t)flen);
    if (rc == -ENOBUFS || rc == -EAGAIN) {
      /* Kernel credit update still in flight; hold fragment at head until next MSG_STATE */
      p->credits_avail = 0u;
      return;
    }
    p->acl_q_head = (uint8_t)((p->acl_q_head + 1u) % BT_ACL_TX_Q_CAP);
    p->acl_q_count--;
    p->credits_avail--;
  }
}

static inline int16_t bt_clamp_i16(int32_t v, int16_t lo, int16_t hi)
{
  if (v < lo) return lo;
  if (v > hi) return hi;
  return (int16_t)v;
}

static inline bool bt_proto_send_l2cap(struct bt_proto_ctx *p, uint16_t cid, const uint8_t *payload, size_t len)
{
  if (!p->connected || len > 512u) return false;

  /* 120Hz Smooth Mouse coalescing: if credits_avail == 0 and the tail queued packet is an unfragmented
   * Mouse Report ID 2 notification with identical button state, accumulate (dx, dy, wheel) in place! */
  if (p->credits_avail == 0u && p->acl_q_count > 0u &&
      cid == BT_L2CAP_CID_ATT && len == 7u &&
      payload[0] == BT_ATT_OP_HANDLE_VAL_NTF && bt_get_le16(payload + 1) == H_HID_MOUSE_IN_VAL) {
    uint8_t tail_idx = (uint8_t)((p->acl_q_head + p->acl_q_count - 1u) % BT_ACL_TX_Q_CAP);
    struct bt_acl_frag_item *tail = &p->acl_q[tail_idx];
    if (tail->pb_flag == 0x00u && tail->len == 11u &&
        bt_get_le16(tail->data) == 7u && bt_get_le16(tail->data + 2) == BT_L2CAP_CID_ATT &&
        tail->data[4] == BT_ATT_OP_HANDLE_VAL_NTF && bt_get_le16(tail->data + 5) == H_HID_MOUSE_IN_VAL &&
        tail->data[7] == payload[3]) {
      int32_t dx = (int8_t)tail->data[8]  + (int8_t)payload[4];
      int32_t dy = (int8_t)tail->data[9]  + (int8_t)payload[5];
      int32_t wh = (int8_t)tail->data[10] + (int8_t)payload[6];
      tail->data[8]  = (uint8_t)(int8_t)bt_clamp_i16(dx, -127, 127);
      tail->data[9]  = (uint8_t)(int8_t)bt_clamp_i16(dy, -127, 127);
      tail->data[10] = (uint8_t)(int8_t)bt_clamp_i16(wh, -127, 127);
      return true;
    }
  }

  uint8_t l2cap[516];
  bt_put_le16(l2cap,     (uint16_t)len);
  bt_put_le16(l2cap + 2, cid);
  if (len && payload) memcpy(l2cap + 4, payload, len);
  size_t total = 4u + len;

  uint16_t mtu = p->acl_tx_mtu;
  if (mtu < 27u)  mtu = 27u;
  if (mtu > 251u) mtu = 251u;

  size_t frags_needed = (total + mtu - 1u) / mtu;
  if (p->acl_q_count + frags_needed > BT_ACL_TX_Q_CAP) return false;

  size_t off = 0;
  bool first = true;
  while (off < total) {
    size_t chunk = (total - off) < mtu ? (total - off) : mtu;
    uint8_t idx = (uint8_t)((p->acl_q_head + p->acl_q_count) % BT_ACL_TX_Q_CAP);
    p->acl_q[idx].pb_flag = first ? 0x00u : 0x01u; /* 0x00 = LE Host->Ctrl First Non-Auto-Flushable */
    p->acl_q[idx].len     = (uint16_t)chunk;
    memcpy(p->acl_q[idx].data, l2cap + off, chunk);
    p->acl_q_count++;
    off += chunk;
    first = false;
  }

  bt_proto_pump_acl_tx(p);
  return true;
}

/* ------------------------------------------------------------------------- L2CAP Signaling (CID 0x0005) */
static inline void bt_proto_request_fast_conn_params(struct bt_proto_ctx *p)
{
  if (!p->connected || p->conn_param_req_sent) return;
  p->conn_param_req_sent = true;
  if (++p->l2cap_sig_ident == 0u) p->l2cap_sig_ident = 1u;

  /* Connection Parameter Update Request (0x12): min=6 (7.5ms), max=12 (15ms), latency=0, timeout=200 (2.0s) */
  uint8_t sig[12];
  sig[0] = 0x12u;
  sig[1] = p->l2cap_sig_ident;
  bt_put_le16(sig + 2, 8u);
  bt_put_le16(sig + 4, 6u);
  bt_put_le16(sig + 6, 12u);
  bt_put_le16(sig + 8, 0u);
  bt_put_le16(sig + 10, 200u);
  bt_proto_send_l2cap(p, BT_L2CAP_CID_SIG, sig, sizeof sig);
}

static inline void bt_proto_on_l2cap_sig(struct bt_proto_ctx *p, const uint8_t *pdu, size_t len)
{
  if (len < 4u) return;
  uint8_t  code  = pdu[0];
  uint8_t  ident = pdu[1];
  uint16_t clen  = bt_get_le16(pdu + 2);
  if (4u + clen > len) return;

  if (code == 0x01u || code == 0x13u) {
    /* Command Reject (0x01) or Connection Parameter Update Response (0x13) */
    return;
  }
  if (code == 0x12u && clen >= 8u) {
    /* Connection Parameter Update Request -> Respond Accepted (0x0000) */
    uint8_t rsp[6];
    rsp[0] = 0x13u;
    rsp[1] = ident;
    bt_put_le16(rsp + 2, 2u);
    bt_put_le16(rsp + 4, 0x0000u);
    bt_proto_send_l2cap(p, BT_L2CAP_CID_SIG, rsp, sizeof rsp);
    return;
  }
  if (code == 0x14u && clen >= 10u) {
    /* LE Credit Based Connection Request -> Reject with LE_PSM not supported (0x0002) */
    uint8_t rsp[14];
    memset(rsp, 0, sizeof rsp);
    rsp[0] = 0x15u;
    rsp[1] = ident;
    bt_put_le16(rsp + 2, 10u);
    bt_put_le16(rsp + 12, 0x0002u);
    bt_proto_send_l2cap(p, BT_L2CAP_CID_SIG, rsp, sizeof rsp);
    return;
  }
  /* Unknown request -> Command Reject (0x01), reason 0x0000 (Command not understood) */
  uint8_t rej[6];
  rej[0] = 0x01u;
  rej[1] = ident;
  bt_put_le16(rej + 2, 2u);
  bt_put_le16(rej + 4, 0x0000u);
  bt_proto_send_l2cap(p, BT_L2CAP_CID_SIG, rej, sizeof rej);
}

/* ------------------------------------------------------------------------- BLE SMP Peripheral (CID 0x0006) */
static inline void bt_smp_reset(struct bt_smp_session *s)
{
  bt_wipe(s, sizeof *s);
  s->state = BT_SMP_IDLE;
}

static inline void bt_smp_send_failed(struct bt_proto_ctx *p, uint8_t reason)
{
  p->last_smp_err = reason;
  uint8_t pdu[2] = { BT_SMP_CMD_PAIRING_FAILED, reason };
  bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, pdu, sizeof pdu);
  bt_smp_reset(&p->smp);
  if (p->on_ble_state) p->on_ble_state(p->cb_user);
}

static inline void bt_proto_send_security_req(struct bt_proto_ctx *p)
{
  if (!p->connected || p->encrypted || p->smp.state != BT_SMP_IDLE) return;
  p->security_req_sent = true;
  uint8_t pdu[2] = { BT_SMP_CMD_SECURITY_REQ, 0x09u }; /* Bonding (0x01) | SC (0x08) */
  bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, pdu, sizeof pdu);
}

static inline void bt_proto_on_smp(struct bt_proto_ctx *p, const uint8_t *pdu, size_t len)
{
  if (len < 1u) return;
  uint8_t code = pdu[0];
  struct bt_smp_session *s = &p->smp;

  if (code == BT_SMP_CMD_PAIRING_FAILED) {
    bt_smp_reset(s);
    return;
  }

  switch (code) {
    case BT_SMP_CMD_PAIRING_REQ: {
      if (len < 7u) { bt_smp_send_failed(p, BT_SMP_ERR_INVALID_PARAMS); return; }
      uint8_t max_ks = pdu[4];
      if (max_ks < 7u || max_ks > 16u) { bt_smp_send_failed(p, BT_SMP_ERR_ENC_KEY_SIZE); return; }

      bt_smp_reset(s);
      p->security_req_sent = true;
      memcpy(s->preq, pdu, 7);
      s->use_sc  = (pdu[3] & 0x08u) != 0u;
      s->do_bond = (pdu[3] & 0x01u) != 0u;

      uint8_t init_kd = s->use_sc ? (uint8_t)(pdu[5] & 0x02u) : (uint8_t)(pdu[5] & 0x03u);
      uint8_t resp_kd = s->use_sc ? (uint8_t)(pdu[6] & 0x02u) : (uint8_t)(pdu[6] & 0x03u);
      uint8_t auth    = (uint8_t)((s->use_sc ? 0x08u : 0x00u) | (s->do_bond ? 0x01u : 0x00u));

      s->pres[0] = BT_SMP_CMD_PAIRING_RSP;
      s->pres[1] = 0x03u; /* IO_Capability = NoInputNoOutput (1-tap zero-PIN iOS Just-Works!) */
      s->pres[2] = 0x00u; /* OOB = Not present */
      s->pres[3] = auth;
      s->pres[4] = 0x10u; /* Max Encryption Key Size = 16 */
      s->pres[5] = init_kd;
      s->pres[6] = resp_kd;

      bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, s->pres, 7);
      s->state = s->use_sc ? BT_SMP_SC_WAIT_PUBKEY : BT_SMP_LEG_WAIT_CONFIRM;
      return;
    }

    case BT_SMP_CMD_PUBLIC_KEY: {
      if (s->state != BT_SMP_SC_WAIT_PUBKEY || len < 65u) {
        bt_smp_send_failed(p, BT_SMP_ERR_UNSPECIFIED);
        return;
      }
      /* Convert Initiator (iPhone) wire LE PKax, PKay -> BE */
      bt_rev_copy(s->pka_be,      pdu + 1,  32);
      bt_rev_copy(s->pka_be + 32, pdu + 33, 32);

      if (!bt_p256_generate_keypair_be(s->priv_b_be, s->pkb_be)) {
        bt_smp_send_failed(p, BT_SMP_ERR_UNSPECIFIED);
        return;
      }
      if (!bt_p256_dhkey(s->priv_b_be, s->pka_be, s->dhkey_be)) {
        bt_smp_send_failed(p, BT_SMP_ERR_INVALID_PARAMS);
        return;
      }

      /* 1) Send Responder Pairing Public Key (LE wire order) */
      uint8_t pk_pdu[65];
      pk_pdu[0] = BT_SMP_CMD_PUBLIC_KEY;
      bt_rev_copy(pk_pdu + 1,  s->pkb_be,      32);
      bt_rev_copy(pk_pdu + 33, s->pkb_be + 32, 32);
      bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, pk_pdu, sizeof pk_pdu);

      /* 2) Just-Works Responder immediately sends Pairing Confirm Cb = f4(PKbx, PKax, Nb, 0) */
      if (!bt_random_bytes(s->nb_be, 16)) {
        bt_smp_send_failed(p, BT_SMP_ERR_UNSPECIFIED);
        return;
      }
      uint8_t cb_be[16], cfm_pdu[17];
      bt_smp_f4_be(s->pkb_be, s->pka_be, s->nb_be, 0x00u, cb_be);
      cfm_pdu[0] = BT_SMP_CMD_PAIRING_CONFIRM;
      bt_rev_copy(cfm_pdu + 1, cb_be, 16);
      bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, cfm_pdu, sizeof cfm_pdu);
      bt_wipe(cb_be, sizeof cb_be);

      s->state = BT_SMP_SC_WAIT_RANDOM;
      return;
    }

    case BT_SMP_CMD_PAIRING_CONFIRM: {
      if (s->state != BT_SMP_LEG_WAIT_CONFIRM || len < 17u) {
        bt_smp_send_failed(p, BT_SMP_ERR_UNSPECIFIED);
        return;
      }
      memcpy(s->ca_le, pdu + 1, 16);
      if (!bt_random_bytes(s->srand_le, 16)) {
        bt_smp_send_failed(p, BT_SMP_ERR_UNSPECIFIED);
        return;
      }
      static const uint8_t kZero16[16] = {0};
      uint8_t cfm_pdu[17];
      cfm_pdu[0] = BT_SMP_CMD_PAIRING_CONFIRM;
      bt_smp_c1_le(kZero16, s->srand_le, s->preq, s->pres,
                   p->ota_peer_type, p->ota_peer_addr_le,
                   p->ota_local_type, p->ota_local_addr_le, cfm_pdu + 1);
      bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, cfm_pdu, sizeof cfm_pdu);
      s->state = BT_SMP_LEG_WAIT_RANDOM;
      return;
    }

    case BT_SMP_CMD_PAIRING_RANDOM: {
      if (len < 17u) { bt_smp_send_failed(p, BT_SMP_ERR_INVALID_PARAMS); return; }

      if (s->state == BT_SMP_SC_WAIT_RANDOM) {
        bt_rev_copy(s->na_be, pdu + 1, 16);

        uint8_t rnd_pdu[17];
        rnd_pdu[0] = BT_SMP_CMD_PAIRING_RANDOM;
        bt_rev_copy(rnd_pdu + 1, s->nb_be, 16);
        bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, rnd_pdu, sizeof rnd_pdu);

        uint8_t a1_be7[7], a2_be7[7], ltk_be[16];
        bt_smp_addr_to_be7(a1_be7, p->ota_peer_type, p->ota_peer_addr_le);
        bt_smp_addr_to_be7(a2_be7, p->ota_local_type, p->ota_local_addr_le);
        bt_smp_f5_be(s->dhkey_be, s->na_be, s->nb_be, a1_be7, a2_be7, s->mackey_be, ltk_be);

        uint8_t ksize = s->preq[4];
        if (ksize < 16u) memset(ltk_be, 0, 16u - ksize);
        bt_rev_copy(s->derived_ltk_le, ltk_be, 16);
        bt_wipe(ltk_be, sizeof ltk_be);

        s->state = BT_SMP_SC_WAIT_DHKEY_CHECK;
        return;
      }

      if (s->state == BT_SMP_LEG_WAIT_RANDOM) {
        static const uint8_t kZero16[16] = {0};
        uint8_t mrand_le[16], exp_ca_le[16];
        memcpy(mrand_le, pdu + 1, 16);
        bt_smp_c1_le(kZero16, mrand_le, s->preq, s->pres,
                     p->ota_peer_type, p->ota_peer_addr_le,
                     p->ota_local_type, p->ota_local_addr_le, exp_ca_le);
        if (!bt_ct_memeq(exp_ca_le, s->ca_le, 16)) {
          bt_smp_send_failed(p, BT_SMP_ERR_CONFIRM_FAILED);
          return;
        }
        uint8_t rnd_pdu[17];
        rnd_pdu[0] = BT_SMP_CMD_PAIRING_RANDOM;
        memcpy(rnd_pdu + 1, s->srand_le, 16);
        bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, rnd_pdu, sizeof rnd_pdu);

        uint8_t srand_be[16], mrand_be[16], stk_be[16];
        bt_rev_copy(srand_be, s->srand_le, 16);
        bt_rev_copy(mrand_be, mrand_le, 16);
        bt_smp_s1_be(kZero16, srand_be, mrand_be, stk_be);
        uint8_t ksize = s->preq[4];
        if (ksize < 16u) memset(stk_be, 0, 16u - ksize);
        bt_rev_copy(s->stk_le, stk_be, 16);
        s->has_stk = true;
        bt_wipe(srand_be, sizeof srand_be);
        bt_wipe(mrand_be, sizeof mrand_be);
        bt_wipe(stk_be, sizeof stk_be);

        s->state = BT_SMP_WAIT_ENCRYPT;
        return;
      }

      bt_smp_send_failed(p, BT_SMP_ERR_UNSPECIFIED);
      return;
    }

    case BT_SMP_CMD_DHKEY_CHECK: {
      if (s->state != BT_SMP_SC_WAIT_DHKEY_CHECK || len < 17u) {
        bt_smp_send_failed(p, BT_SMP_ERR_UNSPECIFIED);
        return;
      }
      static const uint8_t kZero16[16] = {0};
      uint8_t ea_got_be[16], ea_exp_be[16], eb_be[16], a1_be7[7], a2_be7[7], io_a[3], io_b[3];
      bt_rev_copy(ea_got_be, pdu + 1, 16);
      bt_smp_addr_to_be7(a1_be7, p->ota_peer_type, p->ota_peer_addr_le);
      bt_smp_addr_to_be7(a2_be7, p->ota_local_type, p->ota_local_addr_le);
      bt_smp_pdu_to_iocap_be3(io_a, s->preq);
      bt_smp_pdu_to_iocap_be3(io_b, s->pres);

      bt_smp_f6_be(s->mackey_be, s->na_be, s->nb_be, kZero16, io_a, a1_be7, a2_be7, ea_exp_be);
      if (!bt_ct_memeq(ea_got_be, ea_exp_be, 16)) {
        bt_smp_send_failed(p, BT_SMP_ERR_DHKEY_CHECK);
        return;
      }

      bt_smp_f6_be(s->mackey_be, s->nb_be, s->na_be, kZero16, io_b, a2_be7, a1_be7, eb_be);
      uint8_t eb_pdu[17];
      eb_pdu[0] = BT_SMP_CMD_DHKEY_CHECK;
      bt_rev_copy(eb_pdu + 1, eb_be, 16);
      bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, eb_pdu, sizeof eb_pdu);
      bt_wipe(eb_be, sizeof eb_be);

      s->has_sc_ltk = true;
      s->state      = BT_SMP_WAIT_ENCRYPT;
      return;
    }

    /* Phase 3 Initiator Key Distribution (after link is encrypted) */
    case BT_SMP_CMD_IDENT_INFO: {
      if (!p->encrypted || len < 17u) return;
      if (p->active_bond_idx >= 0 && p->active_bond_idx < (int)BT_MAX_BONDS) {
        struct bt_bond_entry *b = &p->store.bonds[p->active_bond_idx];
        memcpy(b->peer_irk_le, pdu + 1, 16);
        b->has_irk = 1u;
        bt_proto_save_store(p);
      }
      return;
    }

    case BT_SMP_CMD_IDENT_ADDR_INFO: {
      if (!p->encrypted || len < 8u) return;
      if (p->active_bond_idx >= 0 && p->active_bond_idx < (int)BT_MAX_BONDS) {
        struct bt_bond_entry *b = &p->store.bonds[p->active_bond_idx];
        b->id_addr_type = (uint8_t)(pdu[1] & 0x01u);
        memcpy(b->id_addr_le, pdu + 2, 6);
        b->has_id_addr = 1u;
        bt_proto_save_store(p);
      }
      s->await_init_kdist &= (uint8_t)~0x02u;
      if (s->state == BT_SMP_PHASE3_RX && s->await_init_kdist == 0u) bt_smp_reset(s);
      return;
    }

    case BT_SMP_CMD_ENCRYPT_INFO:
    case BT_SMP_CMD_MASTER_IDENT: {
      if (!p->encrypted) return;
      if (code == BT_SMP_CMD_MASTER_IDENT) {
        s->await_init_kdist &= (uint8_t)~0x01u;
        if (s->state == BT_SMP_PHASE3_RX && s->await_init_kdist == 0u) bt_smp_reset(s);
      }
      return;
    }

    default:
      bt_smp_send_failed(p, BT_SMP_ERR_CMD_NOT_SUPP);
      return;
  }
}

/* ------------------------------------------------------------------------- L2CAP Reassembly & Dispatch */
static inline void bt_proto_on_l2cap_pdu(struct bt_proto_ctx *p, uint16_t cid, const uint8_t *payload, size_t len)
{
  if (cid == BT_L2CAP_CID_ATT)      bt_gatt_on_att_pdu(&p->gatt, payload, len);
  else if (cid == BT_L2CAP_CID_SMP) bt_proto_on_smp(p, payload, len);
  else if (cid == BT_L2CAP_CID_SIG) bt_proto_on_l2cap_sig(p, payload, len);
}

static inline void bt_proto_on_acl_rx(struct bt_proto_ctx *p, const uint8_t *raw, size_t raw_len)
{
  const uint8_t *acl = raw;
  size_t alen = raw_len;
  /* Support both H4-prefixed (0x02 + 4-byte ACL hdr + data) and unprefixed (4-byte ACL hdr + data) */
  if (alen >= 5u && acl[0] == 0x02u && (size_t)bt_get_le16(acl + 3) + 5u == alen) {
    acl++;
    alen--;
  }
  if (alen < 4u) return;
  uint16_t hf   = bt_get_le16(acl);
  uint16_t dlen = bt_get_le16(acl + 2);
  if (4u + dlen > alen) return;
  uint16_t handle = hf & 0x0fffu;
  uint8_t  pb     = (uint8_t)((hf >> 12) & 0x03u);
  const uint8_t *data = acl + 4;

  if (p->connected && p->conn_handle != ERHAI_BT_COPROC_NO_HANDLE && handle != p->conn_handle) return;

  if (pb == 0x02u || pb == 0x00u) { /* Start of L2CAP PDU */
    p->rx_l2cap_active = false;
    p->rx_l2cap_have   = 0;
    if (dlen < 4u) return;
    uint16_t pdu_len = bt_get_le16(data);
    size_t total_need = 4u + (size_t)pdu_len;
    if (total_need > sizeof p->rx_l2cap_buf) return;
    if (dlen >= total_need) {
      bt_proto_on_l2cap_pdu(p, bt_get_le16(data + 2), data + 4, pdu_len);
      return;
    }
    memcpy(p->rx_l2cap_buf, data, dlen);
    p->rx_l2cap_have   = dlen;
    p->rx_l2cap_need   = total_need;
    p->rx_l2cap_active = true;
  } else if (pb == 0x01u) { /* Continuing fragment */
    if (!p->rx_l2cap_active) return;
    if (p->rx_l2cap_have + dlen > p->rx_l2cap_need || p->rx_l2cap_have + dlen > sizeof p->rx_l2cap_buf) {
      p->rx_l2cap_active = false;
      p->rx_l2cap_have   = 0;
      return;
    }
    memcpy(p->rx_l2cap_buf + p->rx_l2cap_have, data, dlen);
    p->rx_l2cap_have += dlen;
    if (p->rx_l2cap_have == p->rx_l2cap_need) {
      p->rx_l2cap_active = false;
      uint16_t pdu_len = bt_get_le16(p->rx_l2cap_buf);
      uint16_t cid     = bt_get_le16(p->rx_l2cap_buf + 2);
      bt_proto_on_l2cap_pdu(p, cid, p->rx_l2cap_buf + 4, pdu_len);
    }
  }
}

/* ------------------------------------------------------------------------- Connection Lifecycle & HCI Events */
static inline void bt_proto_emit_state(struct bt_proto_ctx *p)
{
  if (p->on_ble_state) p->on_ble_state(p->cb_user);
}

static inline bool bt_is_nonzero_addr6(const uint8_t a[6])
{
  return (a[0] | a[1] | a[2] | a[3] | a[4] | a[5]) != 0u;
}

static inline void bt_proto_apply_ota_addrs(struct bt_proto_ctx *p, uint8_t raw_peer_type,
                                            const uint8_t peer_addr_le[6],
                                            const uint8_t *local_rpa_opt,
                                            const uint8_t *peer_rpa_opt)
{
  p->peer_is_resolved_id = (raw_peer_type == 0x02u || raw_peer_type == 0x03u);
  p->peer_addr_type      = (uint8_t)(raw_peer_type & 0x01u);
  memcpy(p->peer_addr_le, peer_addr_le, 6);

  /* BT Core Spec Vol 3 Part H 2.3.5.6: SMP A1/A2 MUST be the over-the-air address! */
  if (peer_rpa_opt && bt_is_nonzero_addr6(peer_rpa_opt)) {
    p->ota_peer_type = 0x01u; /* Random RPA */
    memcpy(p->ota_peer_addr_le, peer_rpa_opt, 6);
  } else {
    p->ota_peer_type = (uint8_t)(raw_peer_type & 0x01u);
    memcpy(p->ota_peer_addr_le, peer_addr_le, 6);
  }

  if (local_rpa_opt && bt_is_nonzero_addr6(local_rpa_opt)) {
    p->ota_local_type = 0x01u;
    memcpy(p->ota_local_addr_le, local_rpa_opt, 6);
  } else {
    p->ota_local_type = 0x01u;
    memcpy(p->ota_local_addr_le, p->store.local_addr_le, 6);
  }
}

static inline void bt_proto_handle_connected(struct bt_proto_ctx *p, uint16_t handle,
                                             uint8_t peer_type, const uint8_t peer_addr_le[6],
                                             const uint8_t *local_rpa_opt, const uint8_t *peer_rpa_opt)
{
  p->connected           = true;
  p->advertising         = false;
  p->encrypted           = false;
  p->gatt_disc_pending   = false;
  p->last_smp_err        = 0;
  p->conn_handle         = (uint16_t)(handle & 0x0fffu);
  bt_proto_apply_ota_addrs(p, peer_type, peer_addr_le, local_rpa_opt, peer_rpa_opt);
  p->acl_tx_mtu          = 27u;
  p->rx_l2cap_active     = false;
  p->rx_l2cap_have       = 0;
  p->acl_q_head          = 0;
  p->acl_q_count         = 0;
  p->conn_param_req_sent = false;
  bt_smp_reset(&p->smp);
  bt_gatt_reset_session(&p->gatt);

  p->active_bond_idx = bt_proto_find_bond(p, p->peer_addr_type, p->peer_addr_le);
  if (p->active_bond_idx < 0) {
    p->active_bond_idx = bt_proto_find_bond(p, p->ota_peer_type, p->ota_peer_addr_le);
  }
  if (p->active_bond_idx >= 0) {
    p->gatt.peer_has_bond = true;
    bt_gatt_restore_hid_cccd_mask(&p->gatt, p->store.bonds[p->active_bond_idx].hid_cccd_mask);
  }

  /* Request LE Data Length Extension (251 octets, 2120 us) immediately */
  uint8_t dle[6];
  bt_put_le16(dle,     p->conn_handle);
  bt_put_le16(dle + 2, 251u);
  bt_put_le16(dle + 4, 2120u);
  bt_proto_enqueue_hci_cmd(p, 0x2022u, dle, sizeof dle, false);

  /* Arm 300ms SMP Security Request timer if Central hasn't sent Pairing Request yet */
  p->security_req_sent   = false;
  p->security_req_due_ms = p->now_ms + 300u;

  bt_proto_emit_state(p);
}

static inline void bt_proto_handle_disconnected(struct bt_proto_ctx *p)
{
  bool was_conn = p->connected;
  p->connected           = false;
  p->encrypted           = false;
  p->conn_handle         = ERHAI_BT_COPROC_NO_HANDLE;
  p->credits_avail       = 0;
  p->acl_q_head          = 0;
  p->acl_q_count         = 0;
  p->rx_l2cap_active     = false;
  p->rx_l2cap_have       = 0;
  p->security_req_sent   = false;
  p->conn_param_req_sent = false;
  p->active_bond_idx     = -1;
  bt_smp_reset(&p->smp);
  bt_gatt_reset_session(&p->gatt);

  if (p->radio_ready) {
    p->adv_configured = false;
    bt_proto_configure_advertising(p);
  }
  if (was_conn) bt_proto_emit_state(p);
}

static inline void bt_proto_handle_encrypted(struct bt_proto_ctx *p)
{
  bool first_enc = !p->encrypted;
  p->encrypted      = true;
  p->gatt.encrypted = true;

  struct bt_smp_session *s = &p->smp;
  if (s->state == BT_SMP_WAIT_ENCRYPT) {
    if (s->do_bond) {
      int bidx = bt_proto_alloc_bond(p, p->peer_addr_type, p->peer_addr_le);
      struct bt_bond_entry *b = &p->store.bonds[bidx];
      b->valid          = 1u;
      b->is_sc          = s->use_sc ? 1u : 0u;
      b->key_size       = s->preq[4];
      b->peer_addr_type = p->peer_addr_type;
      memcpy(b->peer_addr_le, p->peer_addr_le, 6);
      if (s->use_sc) {
        memcpy(b->ltk_le, s->derived_ltk_le, 16);
        b->ediv = 0u;
        memset(b->rand_val, 0, 8);
      } else {
        memcpy(b->ltk_le, p->store.local_legacy_ltk_le, 16);
        b->ediv = p->store.local_legacy_ediv;
        memcpy(b->rand_val, p->store.local_legacy_rand, 8);
      }
      b->seq = p->store.next_seq++;
      p->active_bond_idx    = bidx;
      p->gatt.peer_has_bond = true;
      bt_proto_save_store(p);
    }

    /* Responder distributes Phase 3 keys first (Vol 3 Part H 3.6.1) */
    uint8_t resp_kd = s->pres[6];
    if (!s->use_sc && (resp_kd & 0x01u)) {
      uint8_t enc_info[17];
      enc_info[0] = BT_SMP_CMD_ENCRYPT_INFO;
      memcpy(enc_info + 1, p->store.local_legacy_ltk_le, 16);
      bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, enc_info, sizeof enc_info);

      uint8_t mid[11];
      mid[0] = BT_SMP_CMD_MASTER_IDENT;
      bt_put_le16(mid + 1, p->store.local_legacy_ediv);
      memcpy(mid + 3, p->store.local_legacy_rand, 8);
      bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, mid, sizeof mid);
    }
    if (resp_kd & 0x02u) {
      uint8_t id_info[17];
      id_info[0] = BT_SMP_CMD_IDENT_INFO;
      memcpy(id_info + 1, p->store.local_irk_le, 16);
      bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, id_info, sizeof id_info);

      uint8_t addr_info[8];
      addr_info[0] = BT_SMP_CMD_IDENT_ADDR_INFO;
      addr_info[1] = 0x01u; /* Static Random */
      memcpy(addr_info + 2, p->store.local_addr_le, 6);
      bt_proto_send_l2cap(p, BT_L2CAP_CID_SMP, addr_info, sizeof addr_info);
    }

    if (s->pres[5] != 0u) {
      s->await_init_kdist = s->pres[5];
      s->state = BT_SMP_PHASE3_RX;
    } else {
      bt_smp_reset(s);
    }
  }

  if (p->peer_is_resolved_id && p->active_bond_idx >= 0 && p->active_bond_idx < (int)BT_MAX_BONDS) {
    struct bt_bond_entry *b = &p->store.bonds[p->active_bond_idx];
    b->has_id_addr  = 1u;
    b->id_addr_type = p->peer_addr_type;
    memcpy(b->id_addr_le, p->peer_addr_le, 6);
    bt_proto_save_store(p);
  }
  if (first_enc) {
    bt_proto_emit_state(p);
    /* Give iOS 280ms head-start to read 0x2A4B HID Report Map & write HID CCCDs without ATT overlap */
    p->gatt_disc_pending = true;
    p->gatt_disc_due_ms  = p->now_ms + 280u;
  }
}

static inline void bt_proto_on_ltk_request(struct bt_proto_ctx *p, uint16_t handle,
                                           const uint8_t rand_le[8], uint16_t ediv)
{
  static const uint8_t kZero8[8] = {0};
  bool is_zero_div = (ediv == 0u && memcmp(rand_le, kZero8, 8) == 0);
  const uint8_t *found_ltk = NULL;

  if (is_zero_div && p->smp.has_sc_ltk) {
    found_ltk = p->smp.derived_ltk_le;
  } else if (is_zero_div && p->smp.has_stk) {
    found_ltk = p->smp.stk_le;
  } else if (!is_zero_div) {
    for (int i = 0; i < (int)BT_MAX_BONDS; i++) {
      const struct bt_bond_entry *b = &p->store.bonds[i];
      if (b->valid && !b->is_sc && b->ediv == ediv && memcmp(b->rand_val, rand_le, 8) == 0) {
        found_ltk = b->ltk_le;
        p->active_bond_idx = i;
        break;
      }
    }
  } else {
    int idx = bt_proto_find_bond(p, p->peer_addr_type, p->peer_addr_le);
    if (idx >= 0 && p->store.bonds[idx].is_sc) {
      found_ltk = p->store.bonds[idx].ltk_le;
      p->active_bond_idx = idx;
    }
  }

  if (found_ltk) {
    p->gatt.peer_has_bond = true;
    if (p->active_bond_idx >= 0) {
      bt_gatt_restore_hid_cccd_mask(&p->gatt, p->store.bonds[p->active_bond_idx].hid_cccd_mask);
    }
    /* 0x201a HCI_LE_Long_Term_Key_Request_Reply */
    uint8_t prm[18];
    bt_put_le16(prm, handle & 0x0fffu);
    memcpy(prm + 2, found_ltk, 16);
    bt_proto_enqueue_hci_cmd(p, 0x201au, prm, sizeof prm, true);
  } else {
    /* 0x201b HCI_LE_Long_Term_Key_Request_Negative_Reply (triggers clean iOS re-pair!) */
    uint8_t prm[2];
    bt_put_le16(prm, handle & 0x0fffu);
    bt_proto_enqueue_hci_cmd(p, 0x201bu, prm, sizeof prm, true);
  }
}

static inline void bt_proto_on_cmd_done(struct bt_proto_ctx *p, uint16_t opcode, uint8_t status)
{
  /* WCN7860 hardware safety: if 0x2035 arrived before 0x2036 created Adv_Handle 0x0f (status != 0),
   * replay 0x2035 at head of queue right after 0x2036 succeeds! */
  if (opcode == 0x2035u && status != 0x00u && !p->connected) {
    p->adv_need_2035_replay = true;
  } else if (opcode == 0x2036u && status == 0x00u && p->adv_need_2035_replay && !p->connected) {
    p->adv_need_2035_replay = false;
    bt_proto_enqueue_set_rand_addr(p, true);
  } else if (opcode == 0x2039u && !p->connected) {
    bool now_adv = (status == 0x00u);
    if (p->advertising != now_adv) {
      p->advertising = now_adv;
      bt_proto_emit_state(p);
    }
  }
}

static inline void bt_proto_on_hci_evt(struct bt_proto_ctx *p, const uint8_t *raw, size_t raw_len)
{
  const uint8_t *ev = raw;
  size_t elen = raw_len;
  /* Support both H4-prefixed (0x04 + evt + plen + params) and unprefixed (evt + plen + params) */
  if (elen >= 3u && ev[0] == 0x04u && (size_t)ev[2] + 3u == elen) {
    ev++;
    elen--;
  }
  if (elen < 2u) return;
  uint8_t code = ev[0];
  uint8_t plen = ev[1];
  if (2u + plen > elen) return;
  const uint8_t *prm = ev + 2;

  switch (code) {
    case 0x0eu: { /* HCI_Command_Complete */
      if (plen < 3u) return;
      uint16_t op     = bt_get_le16(prm + 1);
      uint8_t  status = (plen >= 4u) ? prm[3] : 0x00u;
      if (p->cmd_inflight && (op == p->inflight_opcode || op == 0x0000u)) {
        uint16_t done_op = p->inflight_opcode;
        p->cmd_inflight = false;
        if (op != 0x0000u) bt_proto_on_cmd_done(p, done_op, status);
        bt_proto_pump_hci_cmds(p);
      }
      return;
    }

    case 0x0fu: { /* HCI_Command_Status */
      if (plen < 4u) return;
      uint8_t  status = prm[0];
      uint16_t op     = bt_get_le16(prm + 2);
      if (p->cmd_inflight && (op == p->inflight_opcode || op == 0x0000u)) {
        uint16_t done_op = p->inflight_opcode;
        p->cmd_inflight = false;
        if (op != 0x0000u) bt_proto_on_cmd_done(p, done_op, status);
        bt_proto_pump_hci_cmds(p);
      }
      return;
    }

    case 0x05u: { /* HCI_Disconnection_Complete */
      if (plen < 4u || prm[0] != 0x00u) return;
      uint16_t h = bt_get_le16(prm + 1) & 0x0fffu;
      p->last_disc_reason = prm[3];
      if (p->connected && h == p->conn_handle) bt_proto_handle_disconnected(p);
      return;
    }

    case 0x59u: /* HCI_Encryption_Change [v2] (plen=5: status, handle_lo, handle_hi, enc_enabled, key_size) */
    case 0x08u: { /* HCI_Encryption_Change [v1] */
      if (plen < 4u) return;
      uint8_t  status = prm[0];
      uint16_t h      = bt_get_le16(prm + 1) & 0x0fffu;
      uint8_t  enc    = prm[3];
      if (p->connected && h == p->conn_handle && status == 0x00u && enc != 0u) {
        bt_proto_handle_encrypted(p);
      }
      return;
    }

    case 0x30u: { /* HCI_Encryption_Key_Refresh_Complete */
      if (plen < 3u) return;
      uint8_t  status = prm[0];
      uint16_t h      = bt_get_le16(prm + 1) & 0x0fffu;
      if (p->connected && h == p->conn_handle && status == 0x00u) {
        bt_proto_handle_encrypted(p);
      }
      return;
    }

    case 0x13u: { /* HCI_Number_Of_Completed_Packets (fallback credit return in mock/test) */
      if (plen < 1u) return;
      uint8_t nh = prm[0];
      if (plen < 1u + (size_t)nh * 4u) return;
      for (uint8_t i = 0; i < nh; i++) {
        uint16_t h    = bt_get_le16(prm + 1u + i * 4u) & 0x0fffu;
        uint16_t done = bt_get_le16(prm + 3u + i * 4u);
        if (p->connected && h == p->conn_handle && done > 0u) {
          uint32_t cap = p->max_credits_seen ? p->max_credits_seen : ERHAI_BT_COPROC_RESERVED_LE_CREDITS;
          uint32_t next = (uint32_t)p->credits_avail + done;
          p->credits_avail = (uint8_t)(next > cap ? cap : next);
          bt_proto_pump_acl_tx(p);
        }
      }
      return;
    }

    case 0x3eu: { /* HCI_LE_Meta_Event */
      if (plen < 1u) return;
      uint8_t sub = prm[0];
      if ((sub == 0x01u && plen >= 12u) || (sub == 0x0au && plen >= 12u)) {
        /* LE [Enhanced] Connection Complete */
        if (prm[1] == 0x00u) {
          uint16_t h = bt_get_le16(prm + 2) & 0x0fffu;
          uint8_t ptype = prm[5];
          const uint8_t *paddr = prm + 6;
          const uint8_t *lrpa  = (sub == 0x0au && plen >= 24u) ? (prm + 12) : NULL;
          const uint8_t *prpa  = (sub == 0x0au && plen >= 24u) ? (prm + 18) : NULL;
          if (!p->connected || p->conn_handle != h) {
            if (p->credits_avail == 0u) p->credits_avail = ERHAI_BT_COPROC_RESERVED_LE_CREDITS;
            bt_proto_handle_connected(p, h, ptype, paddr, lrpa, prpa);
          } else {
            /* Update OTA RPA addresses if MSG_STATE arrived before 0x3e/0x0a */
            bt_proto_apply_ota_addrs(p, ptype, paddr, lrpa, prpa);
          }
        }
      } else if (sub == 0x05u && plen >= 13u) {
        /* HCI_LE_Long_Term_Key_Request */
        uint16_t h    = bt_get_le16(prm + 1) & 0x0fffu;
        uint16_t ediv = bt_get_le16(prm + 11);
        if (p->connected && h == p->conn_handle) bt_proto_on_ltk_request(p, h, prm + 3, ediv);
      } else if (sub == 0x06u && plen >= 11u) {
        /* HCI_LE_Remote_Connection_Parameter_Request -> 0x2020 Reply */
        uint16_t h = bt_get_le16(prm + 1) & 0x0fffu;
        uint8_t rep[14];
        bt_put_le16(rep, h);
        memcpy(rep + 2, prm + 3, 8); /* Interval_Min, Interval_Max, Latency, Timeout */
        bt_put_le16(rep + 10, 0u);
        bt_put_le16(rep + 12, 0u);
        bt_proto_enqueue_hci_cmd(p, 0x2020u, rep, sizeof rep, false);
      } else if (sub == 0x07u && plen >= 11u) {
        /* HCI_LE_Data_Length_Change */
        uint16_t h = bt_get_le16(prm + 1) & 0x0fffu;
        uint16_t max_tx = bt_get_le16(prm + 3);
        if (p->connected && h == p->conn_handle && max_tx >= 27u) {
          p->acl_tx_mtu = max_tx > 251u ? 251u : max_tx;
        }
      }
      return;
    }

    default:
      return;
  }
}

static inline void bt_proto_on_state_msg(struct bt_proto_ctx *p, const struct erhai_bt_coproc_state *st)
{
  bool prev_ready = p->radio_ready;
  bool prev_conn  = p->connected;
  uint32_t prev_seq = p->last_adv_reset_seq;

  p->radio_ready        = (st->radio_ready != 0u);
  p->last_adv_reset_seq = st->adv_reset_seq;
  p->credits_avail      = st->credits_avail;
  if (st->credits_avail > p->max_credits_seen) p->max_credits_seen = st->credits_avail;

  if (!p->radio_ready) {
    p->advertising    = false;
    p->adv_configured = false;
    p->cmd_inflight   = false;
    p->cmd_q_head     = 0;
    p->cmd_q_count    = 0;
    if (prev_conn) bt_proto_handle_disconnected(p);
    else if (prev_ready) bt_proto_emit_state(p);
    return;
  }

  if (st->connected && st->conn_handle != ERHAI_BT_COPROC_NO_HANDLE) {
    if (!prev_conn || p->conn_handle != (st->conn_handle & 0x0fffu)) {
      bt_proto_handle_connected(p, st->conn_handle, st->peer_addr_type, st->peer_addr, NULL, NULL);
    }
    bt_proto_pump_acl_tx(p);
  } else {
    if (prev_conn) {
      bt_proto_handle_disconnected(p);
    } else if (!p->adv_configured || prev_seq != st->adv_reset_seq || !prev_ready) {
      p->advertising = false;
      bt_proto_configure_advertising(p);
      bt_proto_emit_state(p);
    }
  }
}

static inline void bt_proto_tick(struct bt_proto_ctx *p, uint64_t now_ms)
{
  p->now_ms = now_ms;
  if (p->cmd_inflight && now_ms >= p->inflight_sent_ms + 2500u) {
    p->cmd_inflight = false;
    bt_proto_pump_hci_cmds(p);
  }
  if (p->connected && !p->encrypted && !p->security_req_sent &&
      p->smp.state == BT_SMP_IDLE && now_ms >= p->security_req_due_ms) {
    bt_proto_send_security_req(p);
  }
  if (p->connected && p->encrypted && p->gatt_disc_pending && now_ms >= p->gatt_disc_due_ms) {
    p->gatt_disc_pending = false;
    bt_gatt_start_discovery(&p->gatt);
  }
}

/* GATT callbacks wired into bt_proto_ctx */
static inline void bt_proto_gatt_send_att_cb(void *user, const uint8_t *pdu, size_t len)
{
  struct bt_proto_ctx *p = (struct bt_proto_ctx *)user;
  bt_proto_send_l2cap(p, BT_L2CAP_CID_ATT, pdu, len);
}

static inline void bt_proto_gatt_cccd_cb(void *user, uint8_t hid_cccd_mask)
{
  struct bt_proto_ctx *p = (struct bt_proto_ctx *)user;
  if (p->active_bond_idx >= 0 && p->active_bond_idx < (int)BT_MAX_BONDS) {
    struct bt_bond_entry *b = &p->store.bonds[p->active_bond_idx];
    if (b->valid && b->hid_cccd_mask != hid_cccd_mask) {
      b->hid_cccd_mask = hid_cccd_mask;
      bt_proto_save_store(p);
    }
  }
}

static inline void bt_proto_gatt_ready_cb(void *user)
{
  struct bt_proto_ctx *p = (struct bt_proto_ctx *)user;
  /* Once ANCS + AMS GATT discovery finishes, request 7.5ms-15ms 120Hz connection interval */
  bt_proto_request_fast_conn_params(p);
}

static inline void bt_proto_init(struct bt_proto_ctx *p, const char *state_file, bool persist_enabled)
{
  memset(p, 0, sizeof *p);
  p->conn_handle      = ERHAI_BT_COPROC_NO_HANDLE;
  p->acl_tx_mtu       = 27u;
  p->active_bond_idx  = -1;
  p->persist_enabled  = persist_enabled;
  p->use_h4_prefix    = true;
  p->max_credits_seen = ERHAI_BT_COPROC_RESERVED_LE_CREDITS;
  snprintf(p->state_path, sizeof p->state_path, "%s", state_file ? state_file : BT_DEFAULT_STATE_FILE);

  p->gatt.cb_user         = p;
  p->gatt.send_att        = bt_proto_gatt_send_att_cb;
  p->gatt.on_cccd         = bt_proto_gatt_cccd_cb;
  p->gatt.on_client_ready = bt_proto_gatt_ready_cb;
  bt_gatt_reset_session(&p->gatt);

  bt_proto_load_store(p);
}

#endif /* ERHAI_BT_PROTOCOL_H */
