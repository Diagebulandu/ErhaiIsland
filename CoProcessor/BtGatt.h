/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Dual-Role BLE ATT (CID 0x0004) for erhai-bt-coproc:
 *   - GATT Server: GAP (0x1800), GATT (0x1801), DIS (0x180A), BAS (0x180F),
 *                  HOGP Composite HID (0x1812: Keyboard ID 1, 16-bit Smooth Mouse ID 2, Consumer ID 3)
 *   - GATT Client: Apple ANCS (7905F431-B5CE-4E99-A40F-4B1E122D00D0) +
 *                  Apple AMS  (89D3502B-0F36-433A-8EF4-C502AD55F8DC)
 */
#ifndef ERHAI_BT_GATT_H
#define ERHAI_BT_GATT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define BT_ATT_DEFAULT_MTU 23u
#define BT_ATT_MAX_MTU     247u

/* ATT Opcodes (Core Spec Vol 3 Part F 3.4.8) */
enum {
  BT_ATT_OP_ERROR_RSP            = 0x01u,
  BT_ATT_OP_MTU_REQ              = 0x02u,
  BT_ATT_OP_MTU_RSP              = 0x03u,
  BT_ATT_OP_FIND_INFO_REQ        = 0x04u,
  BT_ATT_OP_FIND_INFO_RSP        = 0x05u,
  BT_ATT_OP_FIND_BY_TYPE_VAL_REQ = 0x06u,
  BT_ATT_OP_FIND_BY_TYPE_VAL_RSP = 0x07u,
  BT_ATT_OP_READ_BY_TYPE_REQ     = 0x08u,
  BT_ATT_OP_READ_BY_TYPE_RSP     = 0x09u,
  BT_ATT_OP_READ_REQ             = 0x0au,
  BT_ATT_OP_READ_RSP             = 0x0bu,
  BT_ATT_OP_READ_BLOB_REQ        = 0x0cu,
  BT_ATT_OP_READ_BLOB_RSP        = 0x0du,
  BT_ATT_OP_READ_BY_GRP_TYPE_REQ = 0x10u,
  BT_ATT_OP_READ_BY_GRP_TYPE_RSP = 0x11u,
  BT_ATT_OP_WRITE_REQ            = 0x12u,
  BT_ATT_OP_WRITE_RSP            = 0x13u,
  BT_ATT_OP_HANDLE_VAL_NTF       = 0x1bu,
  BT_ATT_OP_HANDLE_VAL_IND       = 0x1du,
  BT_ATT_OP_HANDLE_VAL_CFM       = 0x1eu,
  BT_ATT_OP_WRITE_CMD            = 0x52u,
};

/* ATT Error Codes */
enum {
  BT_ATT_ERR_INVALID_HANDLE       = 0x01u,
  BT_ATT_ERR_READ_NOT_PERMITTED   = 0x02u,
  BT_ATT_ERR_WRITE_NOT_PERMITTED  = 0x03u,
  BT_ATT_ERR_INVALID_PDU          = 0x04u,
  BT_ATT_ERR_INSUFF_AUTHEN        = 0x05u,
  BT_ATT_ERR_REQ_NOT_SUPPORTED    = 0x06u,
  BT_ATT_ERR_INVALID_OFFSET       = 0x07u,
  BT_ATT_ERR_ATTR_NOT_FOUND       = 0x0au,
  BT_ATT_ERR_INVALID_ATTR_LEN     = 0x0du,
  BT_ATT_ERR_INSUFF_ENC           = 0x0fu,
  BT_ATT_ERR_UNSUPPORTED_GRP_TYPE = 0x10u,
};

/* GATT Server Handles (0x0001 .. 0x002A) */
enum {
  /* 0x1800 GAP */
  H_GAP_SVC             = 0x0001u,
  H_GAP_NAME_DECL       = 0x0002u,
  H_GAP_NAME_VAL        = 0x0003u,
  H_GAP_APPEAR_DECL     = 0x0004u,
  H_GAP_APPEAR_VAL      = 0x0005u,
  H_GAP_PPCP_DECL       = 0x0006u,
  H_GAP_PPCP_VAL        = 0x0007u,

  /* 0x1801 GATT */
  H_GATT_SVC            = 0x0008u,
  H_GATT_SVC_CHG_DECL   = 0x0009u,
  H_GATT_SVC_CHG_VAL    = 0x000au,
  H_GATT_SVC_CHG_CCCD   = 0x000bu,

  /* 0x180A Device Information */
  H_DIS_SVC             = 0x000cu,
  H_DIS_PNP_DECL        = 0x000du,
  H_DIS_PNP_VAL         = 0x000eu,

  /* 0x180F Battery Service */
  H_BAS_SVC             = 0x000fu,
  H_BAS_LVL_DECL        = 0x0010u,
  H_BAS_LVL_VAL         = 0x0011u,
  H_BAS_LVL_CCCD        = 0x0012u,

  /* 0x1812 HOGP HID Service */
  H_HID_SVC             = 0x0013u,
  H_HID_INFO_DECL       = 0x0014u,
  H_HID_INFO_VAL        = 0x0015u,
  H_HID_CTRL_DECL       = 0x0016u,
  H_HID_CTRL_VAL        = 0x0017u,
  H_HID_PROTO_DECL      = 0x0018u,
  H_HID_PROTO_VAL       = 0x0019u,
  H_HID_MAP_DECL        = 0x001au,
  H_HID_MAP_VAL         = 0x001bu,

  /* Report ID 1: Keyboard Input (8 bytes) */
  H_HID_KBD_IN_DECL     = 0x001cu,
  H_HID_KBD_IN_VAL      = 0x001du,
  H_HID_KBD_IN_CCCD     = 0x001eu,
  H_HID_KBD_IN_REF      = 0x001fu,

  /* Report ID 1: Keyboard LED Output (1 byte) */
  H_HID_KBD_OUT_DECL    = 0x0020u,
  H_HID_KBD_OUT_VAL     = 0x0021u,
  H_HID_KBD_OUT_REF     = 0x0022u,

  /* Report ID 2: 16-bit Smooth Relative Mouse Input (6 bytes) */
  H_HID_MOUSE_IN_DECL   = 0x0023u,
  H_HID_MOUSE_IN_VAL    = 0x0024u,
  H_HID_MOUSE_IN_CCCD   = 0x0025u,
  H_HID_MOUSE_IN_REF    = 0x0026u,

  /* Report ID 3: Consumer Control Input (2 bytes) */
  H_HID_CONS_IN_DECL    = 0x0027u,
  H_HID_CONS_IN_VAL     = 0x0028u,
  H_HID_CONS_IN_CCCD    = 0x0029u,
  H_HID_CONS_IN_REF     = 0x002au,

  H_GATT_MAX_HANDLE     = 0x002au,
};

/* Composite HID Report Descriptor:
 *   Report ID 1: Standard 8-byte Keyboard Input + 1-byte LED Output
 *   Report ID 2: 6-byte Smooth Mouse (uint8 buttons [0..2], int16_le dx [-2047..2047], int16_le dy [-2047..2047], int8 wheel [-127..127])
 *   Report ID 3: 2-byte Consumer Control (uint16_le usage [0x0000..0x03FF])
 */
static const uint8_t kBtHidReportMap[] = {
  /* Report ID 1: Keyboard */
  0x05, 0x01,       /* Usage Page (Generic Desktop) */
  0x09, 0x06,       /* Usage (Keyboard) */
  0xa1, 0x01,       /* Collection (Application) */
  0x85, 0x01,       /*   Report ID (1) */
  0x05, 0x07,       /*   Usage Page (Keyboard/Keypad) */
  0x19, 0xe0,       /*   Usage Minimum (224) */
  0x29, 0xe7,       /*   Usage Maximum (231) */
  0x15, 0x00,       /*   Logical Minimum (0) */
  0x25, 0x01,       /*   Logical Maximum (1) */
  0x75, 0x01,       /*   Report Size (1) */
  0x95, 0x08,       /*   Report Count (8) */
  0x81, 0x02,       /*   Input (Data, Variable, Absolute) - Modifier byte */
  0x95, 0x01,       /*   Report Count (1) */
  0x75, 0x08,       /*   Report Size (8) */
  0x81, 0x01,       /*   Input (Constant) - Reserved byte */
  0x95, 0x05,       /*   Report Count (5) */
  0x75, 0x01,       /*   Report Size (1) */
  0x05, 0x08,       /*   Usage Page (LEDs) */
  0x19, 0x01,       /*   Usage Minimum (1) */
  0x29, 0x05,       /*   Usage Maximum (5) */
  0x91, 0x02,       /*   Output (Data, Variable, Absolute) - LEDs */
  0x95, 0x01,       /*   Report Count (1) */
  0x75, 0x03,       /*   Report Size (3) */
  0x91, 0x01,       /*   Output (Constant) - LED padding */
  0x95, 0x06,       /*   Report Count (6) */
  0x75, 0x08,       /*   Report Size (8) */
  0x15, 0x00,       /*   Logical Minimum (0) */
  0x26, 0xff, 0x00, /*   Logical Maximum (255) */
  0x05, 0x07,       /*   Usage Page (Keyboard/Keypad) */
  0x19, 0x00,       /*   Usage Minimum (0) */
  0x2a, 0xff, 0x00, /*   Usage Maximum (255) */
  0x81, 0x00,       /*   Input (Data, Array) - 6 Keycodes */
  0xc0,             /* End Collection */

  /* Report ID 2: Universal Apple/iOS 8-bit Relative Mouse (4 bytes: buttons, dx, dy, wheel) */
  0x05, 0x01,       /* Usage Page (Generic Desktop) */
  0x09, 0x02,       /* Usage (Mouse) */
  0xa1, 0x01,       /* Collection (Application) */
  0x85, 0x02,       /*   Report ID (2) */
  0x09, 0x01,       /*   Usage (Pointer) */
  0xa1, 0x00,       /*   Collection (Physical) */
  0x05, 0x09,       /*     Usage Page (Buttons) */
  0x19, 0x01,       /*     Usage Minimum (1) */
  0x29, 0x03,       /*     Usage Maximum (3) */
  0x15, 0x00,       /*     Logical Minimum (0) */
  0x25, 0x01,       /*     Logical Maximum (1) */
  0x95, 0x03,       /*     Report Count (3) */
  0x75, 0x01,       /*     Report Size (1) */
  0x81, 0x02,       /*     Input (Data, Variable, Absolute) - L/R/M buttons */
  0x95, 0x01,       /*     Report Count (1) */
  0x75, 0x05,       /*     Report Size (5) */
  0x81, 0x01,       /*     Input (Constant) - Button padding */
  0x05, 0x01,       /*     Usage Page (Generic Desktop) */
  0x09, 0x30,       /*     Usage (X) */
  0x09, 0x31,       /*     Usage (Y) */
  0x09, 0x38,       /*     Usage (Wheel) */
  0x15, 0x81,       /*     Logical Minimum (-127) */
  0x25, 0x7f,       /*     Logical Maximum (127) */
  0x75, 0x08,       /*     Report Size (8) */
  0x95, 0x03,       /*     Report Count (3) */
  0x81, 0x06,       /*     Input (Data, Variable, Relative) - int8 dx, dy, wheel */
  0xc0,             /*   End Collection */
  0xc0,             /* End Collection */

  /* Report ID 3: Consumer Control */
  0x05, 0x0c,       /* Usage Page (Consumer) */
  0x09, 0x01,       /* Usage (Consumer Control) */
  0xa1, 0x01,       /* Collection (Application) */
  0x85, 0x03,       /*   Report ID (3) */
  0x15, 0x00,       /*   Logical Minimum (0) */
  0x26, 0xff, 0x03, /*   Logical Maximum (0x03FF) */
  0x19, 0x00,       /*   Usage Minimum (0) */
  0x2a, 0xff, 0x03, /*   Usage Maximum (0x03FF) */
  0x75, 0x10,       /*   Report Size (16) */
  0x95, 0x01,       /*   Report Count (1) */
  0x81, 0x00,       /*   Input (Data, Array, Absolute) - uint16_le usage */
  0xc0              /* End Collection */
};

/* Apple 128-bit Service & Characteristic UUIDs in ATT Little-Endian Wire Order */
static const uint8_t kUuidAncsSvcLe[16] = {
  0xd0,0x00,0x2d,0x12,0x1e,0x4b,0x0f,0xa4,0x99,0x4e,0xce,0xb5,0x31,0xf4,0x05,0x79
};
static const uint8_t kUuidAncsNotifSrcLe[16] = {
  0xbd,0x1d,0xa2,0x99,0xe6,0x25,0x58,0x8c,0xd9,0x42,0x01,0x63,0x0d,0x12,0xbf,0x9f
};
static const uint8_t kUuidAncsCtrlPtLe[16] = {
  0xd9,0xd9,0xaa,0xfd,0xbd,0x9b,0x21,0x98,0xa8,0x49,0xe1,0x45,0xf3,0xd8,0xd1,0x69
};
static const uint8_t kUuidAncsDataSrcLe[16] = {
  0xfb,0x7b,0x7c,0xce,0x6a,0xb3,0x44,0xbe,0xb5,0x4b,0xd6,0x24,0xe9,0xc6,0xea,0x22
};

static const uint8_t kUuidAmsSvcLe[16] = {
  0xdc,0xf8,0x55,0xad,0x02,0xc5,0xf4,0x8e,0x3a,0x43,0x36,0x0f,0x2b,0x50,0xd3,0x89
};
static const uint8_t kUuidAmsRemoteCmdLe[16] = {
  0xc2,0x51,0xca,0xf7,0x56,0x0e,0xdf,0xb8,0x8a,0x4a,0xb1,0x57,0xd8,0x81,0x3c,0x9b
};
static const uint8_t kUuidAmsEntityUpdLe[16] = {
  0x02,0xc1,0x96,0xba,0x92,0xbb,0x0c,0x9a,0x1f,0x41,0x8d,0x80,0xce,0xab,0x7c,0x2f
};
static const uint8_t kUuidAmsEntityAttrLe[16] = {
  0xd7,0xd5,0xbb,0x70,0xa8,0xa3,0xab,0xa6,0xd8,0x46,0xab,0x23,0x8c,0xf3,0xb2,0xc6
};

static inline uint16_t bt_get_le16(const uint8_t *p)
{
  return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t bt_get_le32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void bt_put_le16(uint8_t *p, uint16_t v)
{
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)(v >> 8);
}

static inline void bt_put_le32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
  p[2] = (uint8_t)((v >> 16) & 0xffu);
  p[3] = (uint8_t)((v >> 24) & 0xffu);
}

struct bt_ancs_event {
  uint32_t uid;
  uint8_t  category;
  uint8_t  flags;
  bool     incoming_call;
  bool     positive;
  bool     negative;
  char     app[128];
  char     title[128];
  char     subtitle[128];
  char     body[384];
};

struct bt_ams_event {
  bool playing;
  char app[128];
  char artist[192];
  char title[192];
};

struct bt_gatt_disc_char {
  uint16_t decl_handle;
  uint16_t val_handle;
  uint16_t end_handle;
  uint8_t  props;
  uint8_t  uuid128[16];
};

enum bt_gatt_client_phase {
  BT_GC_IDLE = 0,
  BT_GC_MTU,
  BT_GC_ANCS_SVC,
  BT_GC_ANCS_CHARS,
  BT_GC_ANCS_DS_DESC,
  BT_GC_ANCS_NS_DESC,
  BT_GC_ANCS_SUB_DS,
  BT_GC_ANCS_SUB_NS,
  BT_GC_AMS_SVC,
  BT_GC_AMS_CHARS,
  BT_GC_AMS_EU_DESC,
  BT_GC_AMS_SUB_EU,
  BT_GC_AMS_CFG_PLAYER,
  BT_GC_AMS_CFG_TRACK,
  BT_GC_READY,
};

#define BT_ANCS_ATTR_QUEUE_CAP 8u
#define BT_GATT_CMD_QUEUE_CAP  8u

struct bt_ancs_pending_meta {
  uint32_t uid;
  uint8_t  category;
  uint8_t  flags;
};

struct bt_gatt_queued_write {
  uint16_t handle;
  uint8_t  len;
  uint8_t  data[24];
};

typedef void (*bt_gatt_send_att_fn)(void *user, const uint8_t *pdu, size_t len);
typedef void (*bt_gatt_on_ancs_fn)(void *user, const struct bt_ancs_event *ev);
typedef void (*bt_gatt_on_ancs_rem_fn)(void *user, uint32_t uid);
typedef void (*bt_gatt_on_ams_fn)(void *user, const struct bt_ams_event *ev);
typedef void (*bt_gatt_on_cccd_fn)(void *user, uint8_t hid_cccd_mask);
typedef void (*bt_gatt_on_ready_fn)(void *user);

struct bt_gatt_ctx {
  uint16_t mtu;
  bool     encrypted;
  bool     peer_has_bond;

  /* Server dynamic state */
  uint8_t  protocol_mode;
  uint8_t  hid_ctrl_pt;
  uint8_t  battery_level;
  uint8_t  kbd_leds;
  uint8_t  last_kbd[8];
  uint8_t  last_mouse[4];
  uint8_t  last_consumer[2];
  uint16_t last_consumer_usage;

  uint16_t cccd_svc_chg;
  uint16_t cccd_battery;
  uint16_t cccd_hid_kbd;
  uint16_t cccd_hid_mouse;
  uint16_t cccd_hid_consumer;

  /* Client state machine */
  enum bt_gatt_client_phase phase;
  uint8_t  pending_req_op;
  uint16_t disc_cursor;

  /* Discovered ANCS handles */
  uint16_t ancs_start, ancs_end;
  uint16_t ancs_ns_val, ancs_ns_cccd;
  uint16_t ancs_cp_val;
  uint16_t ancs_ds_val, ancs_ds_cccd;

  /* Discovered AMS handles */
  uint16_t ams_start, ams_end;
  uint16_t ams_rc_val;
  uint16_t ams_eu_val, ams_eu_cccd;
  uint16_t ams_ea_val;

  struct bt_gatt_disc_char disc_chars[8];
  uint8_t disc_char_count;
  uint16_t desc_search_end;
  uint16_t *desc_target_cccd;

  /* ANCS attribute request FIFO & fragmented Data Source reassembler */
  struct bt_ancs_pending_meta ancs_q[BT_ANCS_ATTR_QUEUE_CAP];
  uint8_t  ancs_q_head;
  uint8_t  ancs_q_count;
  bool     ancs_ds_waiting;
  struct bt_ancs_pending_meta ancs_active;
  uint8_t  ancs_ds_buf[1024];
  size_t   ancs_ds_len;

  /* Outgoing user/IPC GATT write queue (ancs_action / ams_cmd) */
  struct bt_gatt_queued_write write_q[BT_GATT_CMD_QUEUE_CAP];
  uint8_t  write_q_head;
  uint8_t  write_q_count;

  /* Cached AMS metadata */
  struct bt_ams_event ams_state;

  /* Callbacks */
  void                  *cb_user;
  bt_gatt_send_att_fn    send_att;
  bt_gatt_on_ancs_fn     on_ancs;
  bt_gatt_on_ancs_rem_fn on_ancs_removed;
  bt_gatt_on_ams_fn      on_ams;
  bt_gatt_on_cccd_fn     on_cccd;
  bt_gatt_on_ready_fn    on_client_ready;
};

static inline void bt_gatt_reset_session(struct bt_gatt_ctx *g)
{
  void *u = g->cb_user;
  bt_gatt_send_att_fn    sa = g->send_att;
  bt_gatt_on_ancs_fn     oa = g->on_ancs;
  bt_gatt_on_ancs_rem_fn or_ = g->on_ancs_removed;
  bt_gatt_on_ams_fn      om = g->on_ams;
  bt_gatt_on_cccd_fn     oc = g->on_cccd;
  bt_gatt_on_ready_fn    oy = g->on_client_ready;

  memset(g, 0, sizeof *g);
  g->mtu           = BT_ATT_DEFAULT_MTU;
  g->protocol_mode = 0x01u; /* Report Mode */
  g->battery_level = 100u;

  g->cb_user         = u;
  g->send_att        = sa;
  g->on_ancs         = oa;
  g->on_ancs_removed = or_;
  g->on_ams          = om;
  g->on_cccd         = oc;
  g->on_client_ready = oy;
}

static inline uint8_t bt_gatt_get_hid_cccd_mask(const struct bt_gatt_ctx *g)
{
  uint8_t m = 0;
  if (g->cccd_hid_kbd & 1u)      m |= 0x01u;
  if (g->cccd_hid_mouse & 1u)    m |= 0x02u;
  if (g->cccd_hid_consumer & 1u) m |= 0x04u;
  return m;
}

static inline void bt_gatt_restore_hid_cccd_mask(struct bt_gatt_ctx *g, uint8_t mask)
{
  if (mask & 0x01u) g->cccd_hid_kbd = 0x0001u;
  if (mask & 0x02u) g->cccd_hid_mouse = 0x0001u;
  if (mask & 0x04u) g->cccd_hid_consumer = 0x0001u;
}

/* ------------------------------------------------------------------------- GATT Server Attribute Table Lookup */
struct bt_gatt_attr_view {
  uint16_t       handle;
  uint16_t       group_end; /* non-zero for 0x2800 Primary Service */
  uint16_t       uuid16;
  bool           need_enc;
  bool           readable;
  bool           writable_req;
  bool           writable_cmd;
  const uint8_t *val;
  size_t         len;
  uint8_t        scratch[8];
};

static inline bool bt_gatt_lookup_attr(const struct bt_gatt_ctx *g, uint16_t handle, struct bt_gatt_attr_view *v)
{
  memset(v, 0, sizeof *v);
  v->handle = handle;

  auto_decl:
  (void)0;
  #define SET_SVC(end_h, svc_uuid) do { \
    v->uuid16 = 0x2800u; v->group_end = (end_h); v->readable = true; \
    bt_put_le16(v->scratch, (svc_uuid)); v->val = v->scratch; v->len = 2; return true; \
  } while (0)
  #define SET_CHAR_DECL(props, val_h, ch_uuid) do { \
    v->uuid16 = 0x2803u; v->readable = true; \
    v->scratch[0] = (props); bt_put_le16(v->scratch + 1, (val_h)); bt_put_le16(v->scratch + 3, (ch_uuid)); \
    v->val = v->scratch; v->len = 5; return true; \
  } while (0)
  #define SET_CCCD(cccd_val, enc) do { \
    v->uuid16 = 0x2902u; v->readable = true; v->writable_req = true; v->need_enc = (enc); \
    bt_put_le16(v->scratch, (cccd_val)); v->val = v->scratch; v->len = 2; return true; \
  } while (0)
  #define SET_RPT_REF(id, rtype) do { \
    v->uuid16 = 0x2908u; v->readable = true; \
    v->scratch[0] = (id); v->scratch[1] = (rtype); v->val = v->scratch; v->len = 2; return true; \
  } while (0)

  static const uint8_t kDevName[] = "Erhai Continuity";
  static const uint8_t kAppear[]  = { 0xc2u, 0x03u }; /* 0x03C2 HID Mouse (+ Composite Keyboard/Consumer) */
  static const uint8_t kPpcp[]    = { 0x06u, 0x00u, 0x0cu, 0x00u, 0x00u, 0x00u, 0xc8u, 0x00u };
  static const uint8_t kSvcChg[]  = { 0x01u, 0x00u, 0xffu, 0xffu };
  static const uint8_t kPnpId[]   = { 0x02u, 0xacu, 0x05u, 0x39u, 0x02u, 0x00u, 0x01u };
  static const uint8_t kHidInfo[] = { 0x11u, 0x01u, 0x00u, 0x03u };

  switch (handle) {
    /* 0x1800 GAP */
    case H_GAP_SVC:           SET_SVC(H_GAP_PPCP_VAL, 0x1800u);
    case H_GAP_NAME_DECL:     SET_CHAR_DECL(0x02u, H_GAP_NAME_VAL, 0x2a00u);
    case H_GAP_NAME_VAL:      v->uuid16 = 0x2a00u; v->readable = true; v->val = kDevName; v->len = sizeof(kDevName) - 1u; return true;
    case H_GAP_APPEAR_DECL:   SET_CHAR_DECL(0x02u, H_GAP_APPEAR_VAL, 0x2a01u);
    case H_GAP_APPEAR_VAL:    v->uuid16 = 0x2a01u; v->readable = true; v->val = kAppear; v->len = sizeof kAppear; return true;
    case H_GAP_PPCP_DECL:     SET_CHAR_DECL(0x02u, H_GAP_PPCP_VAL, 0x2a04u);
    case H_GAP_PPCP_VAL:      v->uuid16 = 0x2a04u; v->readable = true; v->val = kPpcp; v->len = sizeof kPpcp; return true;

    /* 0x1801 GATT */
    case H_GATT_SVC:          SET_SVC(H_GATT_SVC_CHG_CCCD, 0x1801u);
    case H_GATT_SVC_CHG_DECL: SET_CHAR_DECL(0x20u, H_GATT_SVC_CHG_VAL, 0x2a05u);
    case H_GATT_SVC_CHG_VAL:  v->uuid16 = 0x2a05u; v->readable = false; v->val = kSvcChg; v->len = sizeof kSvcChg; return true;
    case H_GATT_SVC_CHG_CCCD: SET_CCCD(g->cccd_svc_chg, false);

    /* 0x180A DIS */
    case H_DIS_SVC:           SET_SVC(H_DIS_PNP_VAL, 0x180au);
    case H_DIS_PNP_DECL:      SET_CHAR_DECL(0x02u, H_DIS_PNP_VAL, 0x2a50u);
    case H_DIS_PNP_VAL:       v->uuid16 = 0x2a50u; v->readable = true; v->val = kPnpId; v->len = sizeof kPnpId; return true;

    /* 0x180F Battery */
    case H_BAS_SVC:           SET_SVC(H_BAS_LVL_CCCD, 0x180fu);
    case H_BAS_LVL_DECL:      SET_CHAR_DECL(0x12u, H_BAS_LVL_VAL, 0x2a19u);
    case H_BAS_LVL_VAL:       v->uuid16 = 0x2a19u; v->readable = true; v->scratch[0] = g->battery_level; v->val = v->scratch; v->len = 1; return true;
    case H_BAS_LVL_CCCD:      SET_CCCD(g->cccd_battery, false);

    /* 0x1812 HOGP HID */
    case H_HID_SVC:           SET_SVC(H_HID_CONS_IN_REF, 0x1812u);
    case H_HID_INFO_DECL:     SET_CHAR_DECL(0x02u, H_HID_INFO_VAL, 0x2a4au);
    case H_HID_INFO_VAL:      v->uuid16 = 0x2a4au; v->readable = true; v->val = kHidInfo; v->len = sizeof kHidInfo; return true;
    case H_HID_CTRL_DECL:     SET_CHAR_DECL(0x04u, H_HID_CTRL_VAL, 0x2a4cu);
    case H_HID_CTRL_VAL:      v->uuid16 = 0x2a4cu; v->writable_cmd = true; v->need_enc = true; return true;
    case H_HID_PROTO_DECL:    SET_CHAR_DECL(0x06u, H_HID_PROTO_VAL, 0x2a4eu);
    case H_HID_PROTO_VAL:     v->uuid16 = 0x2a4eu; v->readable = true; v->writable_cmd = true; v->writable_req = true;
                              v->scratch[0] = g->protocol_mode; v->val = v->scratch; v->len = 1; return true;
    case H_HID_MAP_DECL:      SET_CHAR_DECL(0x02u, H_HID_MAP_VAL, 0x2a4bu);
    case H_HID_MAP_VAL:       v->uuid16 = 0x2a4bu; v->readable = true; v->need_enc = true;
                              v->val = kBtHidReportMap; v->len = sizeof kBtHidReportMap; return true;

    case H_HID_KBD_IN_DECL:   SET_CHAR_DECL(0x12u, H_HID_KBD_IN_VAL, 0x2a4du);
    case H_HID_KBD_IN_VAL:    v->uuid16 = 0x2a4du; v->readable = true; v->need_enc = true; v->val = g->last_kbd; v->len = 8; return true;
    case H_HID_KBD_IN_CCCD:   SET_CCCD(g->cccd_hid_kbd, true);
    case H_HID_KBD_IN_REF:    SET_RPT_REF(0x01u, 0x01u);

    case H_HID_KBD_OUT_DECL:  SET_CHAR_DECL(0x0eu, H_HID_KBD_OUT_VAL, 0x2a4du);
    case H_HID_KBD_OUT_VAL:   v->uuid16 = 0x2a4du; v->readable = true; v->writable_req = true; v->writable_cmd = true; v->need_enc = true;
                              v->scratch[0] = g->kbd_leds; v->val = v->scratch; v->len = 1; return true;
    case H_HID_KBD_OUT_REF:   SET_RPT_REF(0x01u, 0x02u);

    case H_HID_MOUSE_IN_DECL: SET_CHAR_DECL(0x12u, H_HID_MOUSE_IN_VAL, 0x2a4du);
    case H_HID_MOUSE_IN_VAL:  v->uuid16 = 0x2a4du; v->readable = true; v->need_enc = true; v->val = g->last_mouse; v->len = 4; return true;
    case H_HID_MOUSE_IN_CCCD: SET_CCCD(g->cccd_hid_mouse, true);
    case H_HID_MOUSE_IN_REF:  SET_RPT_REF(0x02u, 0x01u);

    case H_HID_CONS_IN_DECL:  SET_CHAR_DECL(0x12u, H_HID_CONS_IN_VAL, 0x2a4du);
    case H_HID_CONS_IN_VAL:   v->uuid16 = 0x2a4du; v->readable = true; v->need_enc = true; v->val = g->last_consumer; v->len = 2; return true;
    case H_HID_CONS_IN_CCCD:  SET_CCCD(g->cccd_hid_consumer, true);
    case H_HID_CONS_IN_REF:   SET_RPT_REF(0x03u, 0x01u);
    default:                  goto out_false;
  }
out_false:
  if (0) goto auto_decl;
  #undef SET_SVC
  #undef SET_CHAR_DECL
  #undef SET_CCCD
  #undef SET_RPT_REF
  return false;
}

static inline void bt_gatt_tx(struct bt_gatt_ctx *g, const uint8_t *pdu, size_t len)
{
  if (g->send_att) g->send_att(g->cb_user, pdu, len);
}

static inline void bt_gatt_send_err(struct bt_gatt_ctx *g, uint8_t req_op, uint16_t handle, uint8_t err)
{
  uint8_t rsp[5];
  rsp[0] = BT_ATT_OP_ERROR_RSP;
  rsp[1] = req_op;
  bt_put_le16(rsp + 2, handle);
  rsp[4] = err;
  bt_gatt_tx(g, rsp, sizeof rsp);
}

static inline uint8_t bt_gatt_enc_err(const struct bt_gatt_ctx *g)
{
  return g->peer_has_bond ? BT_ATT_ERR_INSUFF_ENC : BT_ATT_ERR_INSUFF_AUTHEN;
}

/* ------------------------------------------------------------------------- HOGP Server Notifications */
static inline bool bt_gatt_send_hid_ntf(struct bt_gatt_ctx *g, uint16_t val_handle, uint16_t cccd,
                                        const uint8_t *report, size_t report_len)
{
  if (!g->encrypted) return false;
  if (!(cccd & 0x0001u) && !g->peer_has_bond) return false;
  if (3u + report_len > g->mtu) return false;
  uint8_t pdu[32];
  pdu[0] = BT_ATT_OP_HANDLE_VAL_NTF;
  bt_put_le16(pdu + 1, val_handle);
  memcpy(pdu + 3, report, report_len);
  bt_gatt_tx(g, pdu, 3u + report_len);
  return true;
}

static inline bool bt_gatt_notify_keyboard(struct bt_gatt_ctx *g, uint8_t mods, const uint8_t keys[6])
{
  g->last_kbd[0] = mods;
  g->last_kbd[1] = 0x00u;
  memcpy(g->last_kbd + 2, keys, 6);
  return bt_gatt_send_hid_ntf(g, H_HID_KBD_IN_VAL, g->cccd_hid_kbd, g->last_kbd, 8);
}

static inline bool bt_gatt_notify_mouse(struct bt_gatt_ctx *g, uint8_t buttons, int16_t dx, int16_t dy, int8_t wheel)
{
  if (dx < -127) dx = -127;
  if (dx >  127) dx =  127;
  if (dy < -127) dy = -127;
  if (dy >  127) dy =  127;
  g->last_mouse[0] = (uint8_t)(buttons & 0x07u);
  g->last_mouse[1] = (uint8_t)(int8_t)dx;
  g->last_mouse[2] = (uint8_t)(int8_t)dy;
  g->last_mouse[3] = (uint8_t)wheel;
  return bt_gatt_send_hid_ntf(g, H_HID_MOUSE_IN_VAL, g->cccd_hid_mouse, g->last_mouse, 4);
}

static inline bool bt_gatt_notify_consumer(struct bt_gatt_ctx *g, uint16_t usage, bool auto_release)
{
  if (usage == 0u && g->last_consumer_usage == 0u) return true; /* coalesce redundant release */
  bt_put_le16(g->last_consumer, usage);
  g->last_consumer_usage = usage;
  bool ok = bt_gatt_send_hid_ntf(g, H_HID_CONS_IN_VAL, g->cccd_hid_consumer, g->last_consumer, 2);
  if (ok && usage != 0u && auto_release) {
    bt_put_le16(g->last_consumer, 0u);
    g->last_consumer_usage = 0u;
    bt_gatt_send_hid_ntf(g, H_HID_CONS_IN_VAL, g->cccd_hid_consumer, g->last_consumer, 2);
  }
  return ok;
}

/* ------------------------------------------------------------------------- GATT Client: ANCS + AMS Engine */
static inline void bt_gatt_client_send_req(struct bt_gatt_ctx *g, const uint8_t *pdu, size_t len)
{
  g->pending_req_op = pdu[0];
  bt_gatt_tx(g, pdu, len);
}

static inline void bt_gatt_client_write_req(struct bt_gatt_ctx *g, uint16_t handle, const uint8_t *val, size_t len)
{
  uint8_t pdu[32];
  if (3u + len > sizeof pdu) return;
  pdu[0] = BT_ATT_OP_WRITE_REQ;
  bt_put_le16(pdu + 1, handle);
  memcpy(pdu + 3, val, len);
  bt_gatt_client_send_req(g, pdu, 3u + len);
}

static inline void bt_gatt_client_find_svc(struct bt_gatt_ctx *g, const uint8_t uuid_le[16])
{
  uint8_t pdu[23];
  pdu[0] = BT_ATT_OP_FIND_BY_TYPE_VAL_REQ;
  bt_put_le16(pdu + 1, 0x0001u);
  bt_put_le16(pdu + 3, 0xffffu);
  bt_put_le16(pdu + 5, 0x2800u);
  memcpy(pdu + 7, uuid_le, 16);
  bt_gatt_client_send_req(g, pdu, sizeof pdu);
}

static inline void bt_gatt_client_read_chars(struct bt_gatt_ctx *g, uint16_t start_h, uint16_t end_h)
{
  uint8_t pdu[7];
  pdu[0] = BT_ATT_OP_READ_BY_TYPE_REQ;
  bt_put_le16(pdu + 1, start_h);
  bt_put_le16(pdu + 3, end_h);
  bt_put_le16(pdu + 5, 0x2803u);
  bt_gatt_client_send_req(g, pdu, sizeof pdu);
}

static inline void bt_gatt_client_find_info(struct bt_gatt_ctx *g, uint16_t start_h, uint16_t end_h)
{
  uint8_t pdu[5];
  pdu[0] = BT_ATT_OP_FIND_INFO_REQ;
  bt_put_le16(pdu + 1, start_h);
  bt_put_le16(pdu + 3, end_h);
  bt_gatt_client_send_req(g, pdu, sizeof pdu);
}

static inline void bt_gatt_client_pump_idle_queues(struct bt_gatt_ctx *g)
{
  if (g->pending_req_op != 0u || g->phase != BT_GC_READY || !g->encrypted) return;

  /* Priority 1: explicit IPC action commands (ancs_action / ams_cmd) */
  if (g->write_q_count > 0u) {
    struct bt_gatt_queued_write w = g->write_q[g->write_q_head];
    g->write_q_head = (uint8_t)((g->write_q_head + 1u) % BT_GATT_CMD_QUEUE_CAP);
    g->write_q_count--;
    bt_gatt_client_write_req(g, w.handle, w.data, w.len);
    return;
  }

  /* Priority 2: serialized ANCS GetNotificationAttributes (never overlap Data Source streams) */
  if (!g->ancs_ds_waiting && g->ancs_q_count > 0u && g->ancs_cp_val != 0u) {
    struct bt_ancs_pending_meta meta = g->ancs_q[g->ancs_q_head];
    g->ancs_q_head = (uint8_t)((g->ancs_q_head + 1u) % BT_ANCS_ATTR_QUEUE_CAP);
    g->ancs_q_count--;

    g->ancs_active     = meta;
    g->ancs_ds_waiting = true;
    g->ancs_ds_len     = 0;

    /* CommandIDGetNotificationAttributes (0x00) + UID(4) + AppID(0) + Title(1,64) + Subtitle(2,64) + Message(3,256) */
    uint8_t cmd[15];
    cmd[0] = 0x00u;
    bt_put_le32(cmd + 1, meta.uid);
    cmd[5] = 0x00u;                         /* AppIdentifier (no max-len per ANCS spec) */
    cmd[6] = 0x01u; bt_put_le16(cmd + 7,  64u);
    cmd[9] = 0x02u; bt_put_le16(cmd + 10, 64u);
    cmd[12]= 0x03u; bt_put_le16(cmd + 13, 256u);
    bt_gatt_client_write_req(g, g->ancs_cp_val, cmd, sizeof cmd);
  }
}

static inline bool bt_gatt_enqueue_write(struct bt_gatt_ctx *g, uint16_t handle, const uint8_t *data, uint8_t len)
{
  if (handle == 0u || len > sizeof(g->write_q[0].data) || g->write_q_count >= BT_GATT_CMD_QUEUE_CAP) return false;
  uint8_t idx = (uint8_t)((g->write_q_head + g->write_q_count) % BT_GATT_CMD_QUEUE_CAP);
  g->write_q[idx].handle = handle;
  g->write_q[idx].len    = len;
  memcpy(g->write_q[idx].data, data, len);
  g->write_q_count++;
  bt_gatt_client_pump_idle_queues(g);
  return true;
}

static inline bool bt_gatt_send_ancs_action(struct bt_gatt_ctx *g, uint32_t uid, bool positive)
{
  if (!g->encrypted || g->ancs_cp_val == 0u) return false;
  uint8_t cmd[6];
  cmd[0] = 0x02u; /* CommandIDPerformNotificationAction */
  bt_put_le32(cmd + 1, uid);
  cmd[5] = positive ? 0x00u : 0x01u; /* ActionIDPositive = 0, ActionIDNegative = 1 */
  return bt_gatt_enqueue_write(g, g->ancs_cp_val, cmd, sizeof cmd);
}

static inline bool bt_gatt_send_ams_cmd(struct bt_gatt_ctx *g, uint8_t remote_cmd_id)
{
  if (!g->encrypted || g->ams_rc_val == 0u) return false;
  return bt_gatt_enqueue_write(g, g->ams_rc_val, &remote_cmd_id, 1u);
}

static inline void bt_gatt_finalize_char_ranges(struct bt_gatt_ctx *g, uint16_t svc_end)
{
  for (uint8_t i = 0; i < g->disc_char_count; i++) {
    uint16_t next_decl = svc_end;
    for (uint8_t j = 0; j < g->disc_char_count; j++) {
      if (g->disc_chars[j].decl_handle > g->disc_chars[i].decl_handle) {
        uint16_t cand = (uint16_t)(g->disc_chars[j].decl_handle - 1u);
        if (cand < next_decl) next_decl = cand;
      }
    }
    g->disc_chars[i].end_handle = next_decl;
  }
}

static inline const struct bt_gatt_disc_char *bt_gatt_find_disc_char(const struct bt_gatt_ctx *g, const uint8_t uuid_le[16])
{
  for (uint8_t i = 0; i < g->disc_char_count; i++) {
    if (memcmp(g->disc_chars[i].uuid128, uuid_le, 16) == 0) return &g->disc_chars[i];
  }
  return NULL;
}

static inline void bt_gatt_client_advance(struct bt_gatt_ctx *g);

static inline void bt_gatt_start_discovery(struct bt_gatt_ctx *g)
{
  if (!g->encrypted) return;
  if (g->phase != BT_GC_IDLE) return;
  if (g->mtu <= BT_ATT_DEFAULT_MTU) {
    g->phase = BT_GC_MTU;
    uint8_t req[3];
    req[0] = BT_ATT_OP_MTU_REQ;
    bt_put_le16(req + 1, BT_ATT_MAX_MTU);
    bt_gatt_client_send_req(g, req, sizeof req);
  } else {
    g->phase = BT_GC_ANCS_SVC;
    bt_gatt_client_find_svc(g, kUuidAncsSvcLe);
  }
}

static inline void bt_gatt_begin_ams_discovery(struct bt_gatt_ctx *g)
{
  g->disc_char_count = 0;
  g->phase = BT_GC_AMS_SVC;
  bt_gatt_client_find_svc(g, kUuidAmsSvcLe);
}

static inline void bt_gatt_finish_discovery(struct bt_gatt_ctx *g)
{
  g->phase = BT_GC_READY;
  if (g->on_client_ready) g->on_client_ready(g->cb_user);
  bt_gatt_client_pump_idle_queues(g);
}

static inline void bt_gatt_start_desc_search(struct bt_gatt_ctx *g, enum bt_gatt_client_phase ph,
                                             const struct bt_gatt_disc_char *ch, uint16_t *target_cccd)
{
  if (!ch || ch->val_handle >= ch->end_handle) {
    g->phase = ph;
    bt_gatt_client_advance(g);
    return;
  }
  g->phase            = ph;
  g->disc_cursor      = (uint16_t)(ch->val_handle + 1u);
  g->desc_search_end  = ch->end_handle;
  g->desc_target_cccd = target_cccd;
  bt_gatt_client_find_info(g, g->disc_cursor, g->desc_search_end);
}

static inline void bt_gatt_client_advance(struct bt_gatt_ctx *g)
{
  static const uint8_t kCccdNotify[2] = { 0x01u, 0x00u };
  /* Subscribe Player: Name(0), PlaybackInfo(1), Volume(2) */
  static const uint8_t kAmsSubPlayer[4] = { 0x00u, 0x00u, 0x01u, 0x02u };
  /* Subscribe Track: Artist(0), Title(2) */
  static const uint8_t kAmsSubTrack[3]  = { 0x02u, 0x00u, 0x02u };

  switch (g->phase) {
    case BT_GC_MTU:
      g->phase = BT_GC_ANCS_SVC;
      bt_gatt_client_find_svc(g, kUuidAncsSvcLe);
      return;

    case BT_GC_ANCS_SVC:
      if (g->ancs_start == 0u || g->ancs_start >= g->ancs_end) {
        bt_gatt_begin_ams_discovery(g);
        return;
      }
      g->disc_char_count = 0;
      g->disc_cursor     = g->ancs_start;
      g->phase           = BT_GC_ANCS_CHARS;
      bt_gatt_client_read_chars(g, g->disc_cursor, g->ancs_end);
      return;

    case BT_GC_ANCS_CHARS: {
      bt_gatt_finalize_char_ranges(g, g->ancs_end);
      const struct bt_gatt_disc_char *ns = bt_gatt_find_disc_char(g, kUuidAncsNotifSrcLe);
      const struct bt_gatt_disc_char *cp = bt_gatt_find_disc_char(g, kUuidAncsCtrlPtLe);
      const struct bt_gatt_disc_char *ds = bt_gatt_find_disc_char(g, kUuidAncsDataSrcLe);
      if (ns) g->ancs_ns_val = ns->val_handle;
      if (cp) g->ancs_cp_val = cp->val_handle;
      if (ds) g->ancs_ds_val = ds->val_handle;
      if (!ns || !ds) {
        bt_gatt_begin_ams_discovery(g);
        return;
      }
      bt_gatt_start_desc_search(g, BT_GC_ANCS_DS_DESC, ds, &g->ancs_ds_cccd);
      return;
    }

    case BT_GC_ANCS_DS_DESC: {
      const struct bt_gatt_disc_char *ns = bt_gatt_find_disc_char(g, kUuidAncsNotifSrcLe);
      bt_gatt_start_desc_search(g, BT_GC_ANCS_NS_DESC, ns, &g->ancs_ns_cccd);
      return;
    }

    case BT_GC_ANCS_NS_DESC:
      /* CRITICAL per Apple ANCS Spec: Enable Data Source CCCD FIRST, then Notification Source CCCD! */
      if (g->ancs_ds_cccd != 0u) {
        g->phase = BT_GC_ANCS_SUB_DS;
        bt_gatt_client_write_req(g, g->ancs_ds_cccd, kCccdNotify, 2);
      } else if (g->ancs_ns_cccd != 0u) {
        g->phase = BT_GC_ANCS_SUB_NS;
        bt_gatt_client_write_req(g, g->ancs_ns_cccd, kCccdNotify, 2);
      } else {
        bt_gatt_begin_ams_discovery(g);
      }
      return;

    case BT_GC_ANCS_SUB_DS:
      if (g->ancs_ns_cccd != 0u) {
        g->phase = BT_GC_ANCS_SUB_NS;
        bt_gatt_client_write_req(g, g->ancs_ns_cccd, kCccdNotify, 2);
      } else {
        bt_gatt_begin_ams_discovery(g);
      }
      return;

    case BT_GC_ANCS_SUB_NS:
      bt_gatt_begin_ams_discovery(g);
      return;

    case BT_GC_AMS_SVC:
      if (g->ams_start == 0u || g->ams_start >= g->ams_end) {
        bt_gatt_finish_discovery(g);
        return;
      }
      g->disc_char_count = 0;
      g->disc_cursor     = g->ams_start;
      g->phase           = BT_GC_AMS_CHARS;
      bt_gatt_client_read_chars(g, g->disc_cursor, g->ams_end);
      return;

    case BT_GC_AMS_CHARS: {
      bt_gatt_finalize_char_ranges(g, g->ams_end);
      const struct bt_gatt_disc_char *rc = bt_gatt_find_disc_char(g, kUuidAmsRemoteCmdLe);
      const struct bt_gatt_disc_char *eu = bt_gatt_find_disc_char(g, kUuidAmsEntityUpdLe);
      const struct bt_gatt_disc_char *ea = bt_gatt_find_disc_char(g, kUuidAmsEntityAttrLe);
      if (rc) g->ams_rc_val = rc->val_handle;
      if (eu) g->ams_eu_val = eu->val_handle;
      if (ea) g->ams_ea_val = ea->val_handle;
      if (!eu) {
        bt_gatt_finish_discovery(g);
        return;
      }
      bt_gatt_start_desc_search(g, BT_GC_AMS_EU_DESC, eu, &g->ams_eu_cccd);
      return;
    }

    case BT_GC_AMS_EU_DESC:
      if (g->ams_eu_cccd != 0u) {
        g->phase = BT_GC_AMS_SUB_EU;
        bt_gatt_client_write_req(g, g->ams_eu_cccd, kCccdNotify, 2);
      } else {
        bt_gatt_finish_discovery(g);
      }
      return;

    case BT_GC_AMS_SUB_EU:
      g->phase = BT_GC_AMS_CFG_PLAYER;
      bt_gatt_client_write_req(g, g->ams_eu_val, kAmsSubPlayer, sizeof kAmsSubPlayer);
      return;

    case BT_GC_AMS_CFG_PLAYER:
      g->phase = BT_GC_AMS_CFG_TRACK;
      bt_gatt_client_write_req(g, g->ams_eu_val, kAmsSubTrack, sizeof kAmsSubTrack);
      return;

    case BT_GC_AMS_CFG_TRACK:
      bt_gatt_finish_discovery(g);
      return;

    default:
      return;
  }
}

/* Safe UTF-8 copy preventing truncated multi-byte trailing sequence at boundary. */
static inline void bt_copy_utf8_clean(char *dst, size_t dst_cap, const uint8_t *src, size_t src_len)
{
  if (dst_cap == 0) return;
  size_t n = src_len < (dst_cap - 1u) ? src_len : (dst_cap - 1u);
  memcpy(dst, src, n);
  /* Strip incomplete trailing UTF-8 sequence if truncated mid-codepoint */
  if (n > 0) {
    size_t back = 0;
    while (back < n && back < 3u && ((uint8_t)dst[n - 1u - back] & 0xc0u) == 0x80u) back++;
    if (back < n) {
      uint8_t lead = (uint8_t)dst[n - 1u - back];
      size_t need = 0;
      if ((lead & 0x80u) == 0u)         need = 1;
      else if ((lead & 0xe0u) == 0xc0u) need = 2;
      else if ((lead & 0xf0u) == 0xe0u) need = 3;
      else if ((lead & 0xf8u) == 0xf0u) need = 4;
      if (need == 0 || (back + 1u) < need) n -= (back + 1u);
    }
  }
  dst[n] = '\0';
}

static inline void bt_gatt_handle_ancs_ns(struct bt_gatt_ctx *g, const uint8_t *d, size_t len)
{
  if (len < 8u) return;
  uint8_t  event_id = d[0];
  uint8_t  flags    = d[1];
  uint8_t  cat_id   = d[2];
  uint32_t uid      = bt_get_le32(d + 4);

  if (event_id == 2u) { /* EventIDNotificationRemoved */
    if (g->on_ancs_removed) g->on_ancs_removed(g->cb_user, uid);
    return;
  }
  if (event_id != 0u && event_id != 1u) return; /* Added (0) or Modified (1) */

  /* If queue is nearly full, drop non-call pre-existing backlog notifications so live calls never drop */
  if ((flags & 0x04u) && cat_id != 1u && g->ancs_q_count >= (BT_ANCS_ATTR_QUEUE_CAP - 2u)) return;
  if (g->ancs_q_count >= BT_ANCS_ATTR_QUEUE_CAP) {
    /* Evict oldest to make room for newest notification */
    g->ancs_q_head = (uint8_t)((g->ancs_q_head + 1u) % BT_ANCS_ATTR_QUEUE_CAP);
    g->ancs_q_count--;
  }
  uint8_t idx = (uint8_t)((g->ancs_q_head + g->ancs_q_count) % BT_ANCS_ATTR_QUEUE_CAP);
  g->ancs_q[idx].uid      = uid;
  g->ancs_q[idx].category = cat_id;
  g->ancs_q[idx].flags    = flags;
  g->ancs_q_count++;
  bt_gatt_client_pump_idle_queues(g);
}

static inline void bt_gatt_handle_ancs_ds(struct bt_gatt_ctx *g, const uint8_t *d, size_t len)
{
  if (!g->ancs_ds_waiting || len == 0) return;
  if (g->ancs_ds_len + len > sizeof g->ancs_ds_buf) {
    g->ancs_ds_len = 0;
    g->ancs_ds_waiting = false;
    bt_gatt_client_pump_idle_queues(g);
    return;
  }
  memcpy(g->ancs_ds_buf + g->ancs_ds_len, d, len);
  g->ancs_ds_len += len;

  while (g->ancs_ds_waiting && g->ancs_ds_len >= 5u) {
    if (g->ancs_ds_buf[0] != 0x00u) {
      g->ancs_ds_len = 0;
      g->ancs_ds_waiting = false;
      break;
    }
    /* Non-destructively validate whether all 4 requested attributes have arrived completely */
    size_t pos = 5u;
    for (int i = 0; i < 4; i++) {
      if (pos + 3u > g->ancs_ds_len) return; /* Wait for more fragments */
      uint16_t alen = bt_get_le16(g->ancs_ds_buf + pos + 1u);
      if (alen > 512u) {
        g->ancs_ds_len = 0;
        g->ancs_ds_waiting = false;
        bt_gatt_client_pump_idle_queues(g);
        return;
      }
      if (pos + 3u + alen > g->ancs_ds_len) return; /* Wait for more fragments */
      pos += 3u + alen;
    }

    struct bt_ancs_event ev;
    memset(&ev, 0, sizeof ev);
    ev.uid           = bt_get_le32(g->ancs_ds_buf + 1u);
    ev.category      = g->ancs_active.category;
    ev.flags         = g->ancs_active.flags;
    ev.incoming_call = (ev.category == 1u);
    ev.positive      = (ev.flags & 0x08u) != 0u;
    ev.negative      = (ev.flags & 0x10u) != 0u;

    size_t cur = 5u;
    for (int i = 0; i < 4; i++) {
      uint8_t  aid  = g->ancs_ds_buf[cur];
      uint16_t alen = bt_get_le16(g->ancs_ds_buf + cur + 1u);
      const uint8_t *aval = g->ancs_ds_buf + cur + 3u;
      if (aid == 0u)      bt_copy_utf8_clean(ev.app,      sizeof ev.app,      aval, alen);
      else if (aid == 1u) bt_copy_utf8_clean(ev.title,    sizeof ev.title,    aval, alen);
      else if (aid == 2u) bt_copy_utf8_clean(ev.subtitle, sizeof ev.subtitle, aval, alen);
      else if (aid == 3u) bt_copy_utf8_clean(ev.body,     sizeof ev.body,     aval, alen);
      cur += 3u + alen;
    }

    size_t rem = g->ancs_ds_len - pos;
    if (rem > 0) memmove(g->ancs_ds_buf, g->ancs_ds_buf + pos, rem);
    g->ancs_ds_len = rem;
    g->ancs_ds_waiting = false;

    if (g->on_ancs) g->on_ancs(g->cb_user, &ev);
  }
  bt_gatt_client_pump_idle_queues(g);
}

static inline void bt_gatt_handle_ams_eu(struct bt_gatt_ctx *g, const uint8_t *d, size_t len)
{
  /* AMS Entity Update format: [EntityID, AttributeID, EntityUpdateFlags, ValueUTF8...] */
  if (len < 3u) return;
  uint8_t entity_id = d[0];
  uint8_t attr_id   = d[1];
  const uint8_t *val = d + 3;
  size_t vlen = len - 3u;

  bool emit = false;
  if (entity_id == 0u) { /* EntityIDPlayer */
    if (attr_id == 0u) { /* PlayerAttributeIDName */
      bt_copy_utf8_clean(g->ams_state.app, sizeof g->ams_state.app, val, vlen);
    } else if (attr_id == 1u || (attr_id == 2u && memchr(val, ',', vlen) != NULL)) {
      /* PlayerAttributeIDPlaybackInfo ("1,1.0,12.34" = Playing, "0,0.0,12.34" = Paused) */
      bool playing = (vlen >= 1u && val[0] == '1');
      g->ams_state.playing = playing;
      emit = true;
    }
  } else if (entity_id == 2u) { /* EntityIDTrack */
    if (attr_id == 0u) { /* TrackAttributeIDArtist */
      bt_copy_utf8_clean(g->ams_state.artist, sizeof g->ams_state.artist, val, vlen);
      if (g->ams_state.playing) emit = true;
    } else if (attr_id == 2u) { /* TrackAttributeIDTitle */
      bt_copy_utf8_clean(g->ams_state.title, sizeof g->ams_state.title, val, vlen);
      if (g->ams_state.playing) emit = true;
    }
  }
  if (emit && g->on_ams) g->on_ams(g->cb_user, &g->ams_state);
}

/* ------------------------------------------------------------------------- Main ATT Packet Dispatcher (CID 0x0004) */
static inline void bt_gatt_on_att_pdu(struct bt_gatt_ctx *g, const uint8_t *pdu, size_t len)
{
  if (len < 1u) return;
  uint8_t op = pdu[0];

  /* --- 1. Incoming Peer Notifications & Indications (Client role) --- */
  if (op == BT_ATT_OP_HANDLE_VAL_NTF || op == BT_ATT_OP_HANDLE_VAL_IND) {
    if (len < 3u) return;
    uint16_t vh = bt_get_le16(pdu + 1);
    if (op == BT_ATT_OP_HANDLE_VAL_IND) {
      uint8_t cfm = BT_ATT_OP_HANDLE_VAL_CFM;
      bt_gatt_tx(g, &cfm, 1);
    }
    if (vh != 0u && vh == g->ancs_ns_val)      bt_gatt_handle_ancs_ns(g, pdu + 3, len - 3u);
    else if (vh != 0u && vh == g->ancs_ds_val) bt_gatt_handle_ancs_ds(g, pdu + 3, len - 3u);
    else if (vh != 0u && vh == g->ams_eu_val)  bt_gatt_handle_ams_eu(g, pdu + 3, len - 3u);
    return;
  }

  /* --- 2. Incoming Responses to Our Pending Client Request --- */
  if (op == BT_ATT_OP_ERROR_RSP || op == BT_ATT_OP_MTU_RSP ||
      op == BT_ATT_OP_FIND_INFO_RSP || op == BT_ATT_OP_FIND_BY_TYPE_VAL_RSP ||
      op == BT_ATT_OP_READ_BY_TYPE_RSP || op == BT_ATT_OP_READ_BY_GRP_TYPE_RSP ||
      op == BT_ATT_OP_READ_RSP || op == BT_ATT_OP_WRITE_RSP) {
    if (g->pending_req_op == 0u) return;
    uint8_t req_op = g->pending_req_op;
    g->pending_req_op = 0u;

    if (op == BT_ATT_OP_ERROR_RSP) {
      /* End of range (0x0A Attribute Not Found) or unsupported request -> advance state machine */
      if (g->phase == BT_GC_READY) {
        if (req_op == BT_ATT_OP_WRITE_REQ) g->ancs_ds_waiting = false;
        bt_gatt_client_pump_idle_queues(g);
      } else {
        bt_gatt_client_advance(g);
      }
      return;
    }

    if (op == BT_ATT_OP_MTU_RSP && len >= 3u) {
      uint16_t peer_mtu = bt_get_le16(pdu + 1);
      if (peer_mtu < BT_ATT_DEFAULT_MTU) peer_mtu = BT_ATT_DEFAULT_MTU;
      if (peer_mtu > BT_ATT_MAX_MTU)     peer_mtu = BT_ATT_MAX_MTU;
      g->mtu = peer_mtu;
      bt_gatt_client_advance(g);
      return;
    }

    if (op == BT_ATT_OP_FIND_BY_TYPE_VAL_RSP && len >= 5u) {
      uint16_t s = bt_get_le16(pdu + 1);
      uint16_t e = bt_get_le16(pdu + 3);
      if (g->phase == BT_GC_ANCS_SVC) { g->ancs_start = s; g->ancs_end = e; }
      else if (g->phase == BT_GC_AMS_SVC) { g->ams_start = s; g->ams_end = e; }
      bt_gatt_client_advance(g);
      return;
    }

    if (op == BT_ATT_OP_READ_BY_TYPE_RSP && len >= 4u &&
        (g->phase == BT_GC_ANCS_CHARS || g->phase == BT_GC_AMS_CHARS)) {
      uint8_t elen = pdu[1];
      uint16_t svc_end = (g->phase == BT_GC_ANCS_CHARS) ? g->ancs_end : g->ams_end;
      uint16_t last_h = 0;
      if (elen == 21u || elen == 7u) {
        for (size_t off = 2u; off + elen <= len; off += elen) {
          uint16_t dh = bt_get_le16(pdu + off);
          uint8_t  pr = pdu[off + 2];
          uint16_t vh = bt_get_le16(pdu + off + 3);
          last_h = dh;
          if (elen == 21u && g->disc_char_count < 8u) {
            struct bt_gatt_disc_char *dc = &g->disc_chars[g->disc_char_count++];
            dc->decl_handle = dh;
            dc->val_handle  = vh;
            dc->end_handle  = svc_end;
            dc->props       = pr;
            memcpy(dc->uuid128, pdu + off + 5, 16);
          }
        }
      }
      if (last_h != 0u && last_h < svc_end) {
        g->disc_cursor = (uint16_t)(last_h + 1u);
        bt_gatt_client_read_chars(g, g->disc_cursor, svc_end);
      } else {
        bt_gatt_client_advance(g);
      }
      return;
    }

    if (op == BT_ATT_OP_FIND_INFO_RSP && len >= 6u && g->desc_target_cccd != NULL) {
      uint8_t fmt = pdu[1];
      size_t step = (fmt == 0x01u) ? 4u : (fmt == 0x02u ? 18u : 0u);
      uint16_t last_h = 0;
      if (step > 0u) {
        for (size_t off = 2u; off + step <= len; off += step) {
          uint16_t dh = bt_get_le16(pdu + off);
          last_h = dh;
          if (fmt == 0x01u && bt_get_le16(pdu + off + 2) == 0x2902u) {
            *g->desc_target_cccd = dh;
          }
        }
      }
      if (*g->desc_target_cccd == 0u && last_h != 0u && last_h < g->desc_search_end) {
        g->disc_cursor = (uint16_t)(last_h + 1u);
        bt_gatt_client_find_info(g, g->disc_cursor, g->desc_search_end);
      } else {
        g->desc_target_cccd = NULL;
        bt_gatt_client_advance(g);
      }
      return;
    }

    if (op == BT_ATT_OP_WRITE_RSP) {
      if (g->phase == BT_GC_READY) bt_gatt_client_pump_idle_queues(g);
      else                         bt_gatt_client_advance(g);
      return;
    }

    if (g->phase != BT_GC_READY) bt_gatt_client_advance(g);
    else                         bt_gatt_client_pump_idle_queues(g);
    return;
  }

  /* --- 3. Incoming Peer Requests & Commands (Server role) --- */
  switch (op) {
    case BT_ATT_OP_MTU_REQ: {
      if (len < 3u) { bt_gatt_send_err(g, op, 0, BT_ATT_ERR_INVALID_PDU); return; }
      uint16_t c_mtu = bt_get_le16(pdu + 1);
      if (c_mtu < BT_ATT_DEFAULT_MTU) c_mtu = BT_ATT_DEFAULT_MTU;
      if (c_mtu > BT_ATT_MAX_MTU)     c_mtu = BT_ATT_MAX_MTU;
      g->mtu = c_mtu;
      uint8_t rsp[3];
      rsp[0] = BT_ATT_OP_MTU_RSP;
      bt_put_le16(rsp + 1, BT_ATT_MAX_MTU);
      bt_gatt_tx(g, rsp, sizeof rsp);
      return;
    }

    case BT_ATT_OP_READ_BY_GRP_TYPE_REQ: {
      if (len != 7u && len != 21u) { bt_gatt_send_err(g, op, 0, BT_ATT_ERR_INVALID_PDU); return; }
      uint16_t sh = bt_get_le16(pdu + 1);
      uint16_t eh = bt_get_le16(pdu + 3);
      if (sh == 0u || sh > eh) { bt_gatt_send_err(g, op, sh, BT_ATT_ERR_INVALID_HANDLE); return; }
      if (len != 7u || bt_get_le16(pdu + 5) != 0x2800u) {
        bt_gatt_send_err(g, op, sh, len == 7u && bt_get_le16(pdu + 5) == 0x2801u ?
                         BT_ATT_ERR_ATTR_NOT_FOUND : BT_ATT_ERR_UNSUPPORTED_GRP_TYPE);
        return;
      }
      uint8_t rsp[BT_ATT_MAX_MTU];
      rsp[0] = BT_ATT_OP_READ_BY_GRP_TYPE_RSP;
      rsp[1] = 6u; /* start(2) + end(2) + uuid16(2) */
      size_t rlen = 2u;
      for (uint32_t h = sh; h <= eh && h <= H_GATT_MAX_HANDLE; h++) {
        struct bt_gatt_attr_view v;
        if (bt_gatt_lookup_attr(g, (uint16_t)h, &v) && v.uuid16 == 0x2800u) {
          if (rlen + 6u > g->mtu) break;
          bt_put_le16(rsp + rlen,     v.handle);
          bt_put_le16(rsp + rlen + 2, v.group_end);
          memcpy(rsp + rlen + 4, v.val, 2);
          rlen += 6u;
        }
      }
      if (rlen == 2u) bt_gatt_send_err(g, op, sh, BT_ATT_ERR_ATTR_NOT_FOUND);
      else            bt_gatt_tx(g, rsp, rlen);
      return;
    }

    case BT_ATT_OP_FIND_BY_TYPE_VAL_REQ: {
      if (len < 7u) { bt_gatt_send_err(g, op, 0, BT_ATT_ERR_INVALID_PDU); return; }
      uint16_t sh   = bt_get_le16(pdu + 1);
      uint16_t eh   = bt_get_le16(pdu + 3);
      uint16_t type = bt_get_le16(pdu + 5);
      const uint8_t *want = pdu + 7;
      size_t wlen = len - 7u;
      if (sh == 0u || sh > eh) { bt_gatt_send_err(g, op, sh, BT_ATT_ERR_INVALID_HANDLE); return; }
      uint8_t rsp[BT_ATT_MAX_MTU];
      rsp[0] = BT_ATT_OP_FIND_BY_TYPE_VAL_RSP;
      size_t rlen = 1u;
      for (uint32_t h = sh; h <= eh && h <= H_GATT_MAX_HANDLE; h++) {
        struct bt_gatt_attr_view v;
        if (bt_gatt_lookup_attr(g, (uint16_t)h, &v) && v.uuid16 == type &&
            v.readable && !v.need_enc && v.len == wlen && memcmp(v.val, want, wlen) == 0) {
          if (rlen + 4u > g->mtu) break;
          bt_put_le16(rsp + rlen,     v.handle);
          bt_put_le16(rsp + rlen + 2, v.group_end ? v.group_end : v.handle);
          rlen += 4u;
        }
      }
      if (rlen == 1u) bt_gatt_send_err(g, op, sh, BT_ATT_ERR_ATTR_NOT_FOUND);
      else            bt_gatt_tx(g, rsp, rlen);
      return;
    }

    case BT_ATT_OP_READ_BY_TYPE_REQ: {
      if (len != 7u && len != 21u) { bt_gatt_send_err(g, op, 0, BT_ATT_ERR_INVALID_PDU); return; }
      uint16_t sh = bt_get_le16(pdu + 1);
      uint16_t eh = bt_get_le16(pdu + 3);
      if (sh == 0u || sh > eh) { bt_gatt_send_err(g, op, sh, BT_ATT_ERR_INVALID_HANDLE); return; }
      if (len != 7u) { bt_gatt_send_err(g, op, sh, BT_ATT_ERR_ATTR_NOT_FOUND); return; }
      uint16_t uuid16 = bt_get_le16(pdu + 5);

      uint8_t rsp[BT_ATT_MAX_MTU];
      rsp[0] = BT_ATT_OP_READ_BY_TYPE_RSP;
      uint8_t pair_len = 0;
      size_t rlen = 2u;
      for (uint32_t h = sh; h <= eh && h <= H_GATT_MAX_HANDLE; h++) {
        struct bt_gatt_attr_view v;
        if (!bt_gatt_lookup_attr(g, (uint16_t)h, &v) || v.uuid16 != uuid16) continue;
        if (!v.readable) {
          if (rlen == 2u) { bt_gatt_send_err(g, op, v.handle, BT_ATT_ERR_READ_NOT_PERMITTED); return; }
          break;
        }
        if (v.need_enc && !g->encrypted) {
          if (rlen == 2u) { bt_gatt_send_err(g, op, v.handle, bt_gatt_enc_err(g)); return; }
          break;
        }
        size_t max_val = (size_t)(g->mtu - 4u);
        if (max_val > 253u) max_val = 253u;
        size_t vtake = v.len < max_val ? v.len : max_val;
        uint8_t plen = (uint8_t)(2u + vtake);
        if (pair_len == 0u) {
          pair_len = plen;
          rsp[1] = pair_len;
        } else if (plen != pair_len) {
          break;
        }
        if (rlen + pair_len > g->mtu) break;
        bt_put_le16(rsp + rlen, v.handle);
        if (vtake) memcpy(rsp + rlen + 2, v.val, vtake);
        rlen += pair_len;
      }
      if (rlen == 2u) bt_gatt_send_err(g, op, sh, BT_ATT_ERR_ATTR_NOT_FOUND);
      else            bt_gatt_tx(g, rsp, rlen);
      return;
    }

    case BT_ATT_OP_FIND_INFO_REQ: {
      if (len < 5u) { bt_gatt_send_err(g, op, 0, BT_ATT_ERR_INVALID_PDU); return; }
      uint16_t sh = bt_get_le16(pdu + 1);
      uint16_t eh = bt_get_le16(pdu + 3);
      if (sh == 0u || sh > eh) { bt_gatt_send_err(g, op, sh, BT_ATT_ERR_INVALID_HANDLE); return; }
      uint8_t rsp[BT_ATT_MAX_MTU];
      rsp[0] = BT_ATT_OP_FIND_INFO_RSP;
      rsp[1] = 0x01u; /* Format 1: 16-bit UUIDs */
      size_t rlen = 2u;
      for (uint32_t h = sh; h <= eh && h <= H_GATT_MAX_HANDLE; h++) {
        struct bt_gatt_attr_view v;
        if (bt_gatt_lookup_attr(g, (uint16_t)h, &v)) {
          if (rlen + 4u > g->mtu) break;
          bt_put_le16(rsp + rlen,     v.handle);
          bt_put_le16(rsp + rlen + 2, v.uuid16);
          rlen += 4u;
        }
      }
      if (rlen == 2u) bt_gatt_send_err(g, op, sh, BT_ATT_ERR_ATTR_NOT_FOUND);
      else            bt_gatt_tx(g, rsp, rlen);
      return;
    }

    case BT_ATT_OP_READ_REQ:
    case BT_ATT_OP_READ_BLOB_REQ: {
      bool is_blob = (op == BT_ATT_OP_READ_BLOB_REQ);
      if (len < (is_blob ? 5u : 3u)) { bt_gatt_send_err(g, op, 0, BT_ATT_ERR_INVALID_PDU); return; }
      uint16_t h   = bt_get_le16(pdu + 1);
      uint16_t off = is_blob ? bt_get_le16(pdu + 3) : 0u;
      struct bt_gatt_attr_view v;
      if (!bt_gatt_lookup_attr(g, h, &v)) { bt_gatt_send_err(g, op, h, BT_ATT_ERR_INVALID_HANDLE); return; }
      if (!v.readable)                    { bt_gatt_send_err(g, op, h, BT_ATT_ERR_READ_NOT_PERMITTED); return; }
      if (v.need_enc && !g->encrypted)    { bt_gatt_send_err(g, op, h, bt_gatt_enc_err(g)); return; }
      if (off > v.len)                    { bt_gatt_send_err(g, op, h, BT_ATT_ERR_INVALID_OFFSET); return; }

      size_t max_pay = (size_t)(g->mtu - 1u);
      size_t avail   = v.len - off;
      size_t take    = avail < max_pay ? avail : max_pay;
      uint8_t rsp[BT_ATT_MAX_MTU];
      rsp[0] = is_blob ? BT_ATT_OP_READ_BLOB_RSP : BT_ATT_OP_READ_RSP;
      if (take) memcpy(rsp + 1, v.val + off, take);
      bt_gatt_tx(g, rsp, 1u + take);
      return;
    }

    case BT_ATT_OP_WRITE_REQ:
    case BT_ATT_OP_WRITE_CMD: {
      bool is_cmd = (op == BT_ATT_OP_WRITE_CMD);
      if (len < 3u) {
        if (!is_cmd) bt_gatt_send_err(g, op, 0, BT_ATT_ERR_INVALID_PDU);
        return;
      }
      uint16_t h = bt_get_le16(pdu + 1);
      const uint8_t *wval = pdu + 3;
      size_t wlen = len - 3u;
      struct bt_gatt_attr_view v;
      if (!bt_gatt_lookup_attr(g, h, &v)) {
        if (!is_cmd) bt_gatt_send_err(g, op, h, BT_ATT_ERR_INVALID_HANDLE);
        return;
      }
      if ((is_cmd && !v.writable_cmd) || (!is_cmd && !v.writable_req)) {
        if (!is_cmd) bt_gatt_send_err(g, op, h, BT_ATT_ERR_WRITE_NOT_PERMITTED);
        return;
      }
      if (v.need_enc && !g->encrypted) {
        if (!is_cmd) bt_gatt_send_err(g, op, h, bt_gatt_enc_err(g));
        return;
      }

      uint8_t err = 0;
      bool hid_cccd_changed = false;
      switch (h) {
        case H_GATT_SVC_CHG_CCCD:
          if (wlen != 2u) err = BT_ATT_ERR_INVALID_ATTR_LEN;
          else g->cccd_svc_chg = bt_get_le16(wval);
          break;
        case H_BAS_LVL_CCCD:
          if (wlen != 2u) err = BT_ATT_ERR_INVALID_ATTR_LEN;
          else g->cccd_battery = bt_get_le16(wval);
          break;
        case H_HID_KBD_IN_CCCD:
          if (wlen != 2u) err = BT_ATT_ERR_INVALID_ATTR_LEN;
          else { g->cccd_hid_kbd = bt_get_le16(wval); hid_cccd_changed = true; }
          break;
        case H_HID_MOUSE_IN_CCCD:
          if (wlen != 2u) err = BT_ATT_ERR_INVALID_ATTR_LEN;
          else { g->cccd_hid_mouse = bt_get_le16(wval); hid_cccd_changed = true; }
          break;
        case H_HID_CONS_IN_CCCD:
          if (wlen != 2u) err = BT_ATT_ERR_INVALID_ATTR_LEN;
          else { g->cccd_hid_consumer = bt_get_le16(wval); hid_cccd_changed = true; }
          break;
        case H_HID_CTRL_VAL:
          if (wlen != 1u) err = BT_ATT_ERR_INVALID_ATTR_LEN;
          else g->hid_ctrl_pt = wval[0];
          break;
        case H_HID_PROTO_VAL:
          if (wlen != 1u) err = BT_ATT_ERR_INVALID_ATTR_LEN;
          else g->protocol_mode = (wval[0] == 0u) ? 0u : 1u;
          break;
        case H_HID_KBD_OUT_VAL:
          if (wlen < 1u) err = BT_ATT_ERR_INVALID_ATTR_LEN;
          else g->kbd_leds = wval[0];
          break;
        default:
          err = BT_ATT_ERR_WRITE_NOT_PERMITTED;
          break;
      }

      if (!is_cmd) {
        if (err != 0u) bt_gatt_send_err(g, op, h, err);
        else {
          uint8_t rsp = BT_ATT_OP_WRITE_RSP;
          bt_gatt_tx(g, &rsp, 1);
        }
      }
      if (err == 0u && hid_cccd_changed && g->on_cccd) {
        g->on_cccd(g->cb_user, bt_gatt_get_hid_cccd_mask(g));
      }
      return;
    }

    default: {
      /* Any other ATT Client Request (bit 6 == 0, even opcode) receives Request Not Supported (0x06). */
      if ((op & 0x40u) == 0u && (op & 0x01u) == 0u) {
        uint16_t eh = (len >= 3u) ? bt_get_le16(pdu + 1) : 0u;
        bt_gatt_send_err(g, op, eh, BT_ATT_ERR_REQ_NOT_SUPPORTED);
      }
      return;
    }
  }
}

#endif /* ERHAI_BT_GATT_H */
