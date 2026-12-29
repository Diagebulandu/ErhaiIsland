/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* erhai-bt-coproc: Userland BLE Continuity coprocessor daemon for Sm8750Bluetooth (OnePlus Pad 2 Pro).
 *
 *   erhai-bt-coproc [--state-file FILE] [--ipc-port PORT] [--mock-tcp PORT] [--no-h4-prefix]
 *   erhai-bt-coproc --self-test
 */
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#ifdef __APPLE__
#include <sys/kern_control.h>
#include <sys/sys_domain.h>
#endif

#include "BtProtocol.h"

#define BT_MAX_IPC_CLIENTS  16u
#define BT_IPC_RX_BUF_BYTES 16384u
#define BT_IPC_TX_BUF_BYTES 32768u

static volatile sig_atomic_t gStop = 0;
static bool gUseSyslog = false;

static void on_signal(int sig)
{
  (void)sig;
  gStop = 1;
}

static void log_msg(const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  char line[512];
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  fprintf(stderr, "erhai-bt-coproc: %s\n", line);
  if (gUseSyslog) syslog(LOG_NOTICE, "%s", line);
}

static uint64_t monotonic_ms(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static int set_nonblock_cloexec(int fd)
{
  int fl = fcntl(fd, F_GETFL, 0);
  if (fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0) return -errno;
  int fdfl = fcntl(fd, F_GETFD, 0);
  if (fdfl >= 0) (void)fcntl(fd, F_SETFD, fdfl | FD_CLOEXEC);
  return 0;
}

/* ------------------------------------------------------------------------- Minimal Safe JSON Escaper & Parser */
static size_t json_escape_str(char *dst, size_t cap, const char *src)
{
  if (cap == 0) return 0;
  size_t w = 0;
  for (const unsigned char *p = (const unsigned char *)src; *p != 0; p++) {
    unsigned char c = *p;
    const char *esc = NULL;
    char hex_esc[7];
    if (c == '"')       esc = "\\\"";
    else if (c == '\\') esc = "\\\\";
    else if (c == '\b') esc = "\\b";
    else if (c == '\f') esc = "\\f";
    else if (c == '\n') esc = "\\n";
    else if (c == '\r') esc = "\\r";
    else if (c == '\t') esc = "\\t";
    else if (c < 0x20u) {
      snprintf(hex_esc, sizeof hex_esc, "\\u%04x", (unsigned)c);
      esc = hex_esc;
    }
    if (esc) {
      size_t el = strlen(esc);
      if (w + el >= cap) break;
      memcpy(dst + w, esc, el);
      w += el;
    } else {
      if (w + 1u >= cap) break;
      dst[w++] = (char)c;
    }
  }
  dst[w] = '\0';
  return w;
}

static const char *json_find_key_val(const char *js, const char *key)
{
  char pat[64];
  int plen = snprintf(pat, sizeof pat, "\"%s\"", key);
  if (plen <= 0 || (size_t)plen >= sizeof pat) return NULL;

  const char *p = js;
  bool in_str = false;
  while (*p) {
    if (*p == '"' && (p == js || p[-1] != '\\')) {
      if (!in_str && strncmp(p, pat, (size_t)plen) == 0) {
        const char *q = p + plen;
        while (*q && isspace((unsigned char)*q)) q++;
        if (*q == ':') {
          q++;
          while (*q && isspace((unsigned char)*q)) q++;
          return q;
        }
      }
      in_str = !in_str;
    } else if (in_str && *p == '\\' && p[1] != '\0') {
      p++;
    }
    p++;
  }
  return NULL;
}

static bool json_get_string(const char *js, const char *key, char *out, size_t out_cap)
{
  const char *v = json_find_key_val(js, key);
  if (!v || *v != '"' || out_cap == 0) return false;
  v++;
  size_t w = 0;
  while (*v && *v != '"') {
    char c = *v++;
    if (c == '\\' && *v) {
      char e = *v++;
      if (e == '"' || e == '\\' || e == '/') c = e;
      else if (e == 'n') c = '\n';
      else if (e == 'r') c = '\r';
      else if (e == 't') c = '\t';
      else c = e;
    }
    if (w + 1u < out_cap) out[w++] = c;
  }
  out[w] = '\0';
  return (*v == '"');
}

static bool json_get_int64(const char *js, const char *key, int64_t *out)
{
  const char *v = json_find_key_val(js, key);
  if (!v || (*v != '-' && !isdigit((unsigned char)*v))) return false;
  char *end = NULL;
  long long parsed = strtoll(v, &end, 10);
  if (end == v) return false;
  *out = (int64_t)parsed;
  return true;
}

static bool json_get_bool(const char *js, const char *key, bool *out)
{
  const char *v = json_find_key_val(js, key);
  if (!v) return false;
  if (strncmp(v, "true", 4) == 0 || *v == '1')  { *out = true;  return true; }
  if (strncmp(v, "false", 5) == 0 || *v == '0') { *out = false; return true; }
  return false;
}

static bool json_get_u8_array6(const char *js, const char *key, uint8_t out[6])
{
  const char *v = json_find_key_val(js, key);
  if (!v || *v != '[') return false;
  v++;
  memset(out, 0, 6);
  for (int i = 0; i < 6; i++) {
    while (*v && isspace((unsigned char)*v)) v++;
    if (*v == ']') return true;
    char *end = NULL;
    long val = strtol(v, &end, 10);
    if (end == v) return false;
    out[i] = (uint8_t)(val & 0xffL);
    v = end;
    while (*v && isspace((unsigned char)*v)) v++;
    if (*v == ',') v++;
  }
  return true;
}

/* ------------------------------------------------------------------------- Daemon Runtime Context */
struct ipc_client {
  int    fd;
  char   rx_buf[BT_IPC_RX_BUF_BYTES];
  size_t rx_len;
  char   tx_buf[BT_IPC_TX_BUF_BYTES];
  size_t tx_len;
};

struct daemon_ctx {
  struct bt_proto_ctx proto;

  /* Kernel control / mock-tcp transport */
  int      coproc_fd;
  uint16_t mock_tcp_port;
  uint64_t next_reconnect_ms;
  uint8_t  mock_rx_buf[sizeof(struct erhai_bt_coproc_hdr) + ERHAI_BT_COPROC_MAX_PAYLOAD];
  size_t   mock_rx_len;

  /* Local JSON-Lines IPC server (127.0.0.1:19444) */
  int      ipc_listen_fd;
  uint16_t ipc_port;
  struct ipc_client clients[BT_MAX_IPC_CLIENTS];

  /* Optional capture hook for --self-test */
  void (*test_ipc_hook)(void *user, const char *json_line);
  void  *test_ipc_user;
};

static size_t format_ble_state_json(const struct bt_proto_ctx *p, char *out, size_t cap)
{
  char local_mac[18];
  bt_format_addr_colon(p->store.local_addr_le, local_mac);
  bool bonded = (p->active_bond_idx >= 0) || bt_proto_any_bond(p);
  uint8_t cccd_m = bt_gatt_get_hid_cccd_mask(&p->gatt);
  if (p->connected) {
    char peer_mac[18], ota_mac[18];
    bt_format_addr_colon(p->peer_addr_le, peer_mac);
    bt_format_addr_colon(p->ota_peer_addr_le, ota_mac);
    int n = snprintf(out, cap,
      "{\"event\":\"ble_state\",\"radio_ready\":%s,\"advertising\":%s,\"connected\":true,"
      "\"encrypted\":%s,\"bonded\":%s,\"local_addr\":\"%s\",\"peer\":\"%s\",\"ota_peer\":\"%s\","
      "\"smp_state\":%u,\"smp_err\":%u,\"disc_reason\":%u,\"hid_cccd\":%u,\"credits\":%u}\n",
      p->radio_ready ? "true" : "false",
      p->advertising ? "true" : "false",
      p->encrypted ? "true" : "false",
      bonded ? "true" : "false",
      local_mac, peer_mac, ota_mac,
      (unsigned)p->smp.state, (unsigned)p->last_smp_err, (unsigned)p->last_disc_reason, (unsigned)cccd_m, (unsigned)p->credits_avail);
    return (n > 0 && (size_t)n < cap) ? (size_t)n : 0;
  }
  int n = snprintf(out, cap,
    "{\"event\":\"ble_state\",\"radio_ready\":%s,\"advertising\":%s,\"connected\":false,"
    "\"encrypted\":false,\"bonded\":%s,\"local_addr\":\"%s\",\"peer\":null,"
    "\"smp_err\":%u,\"disc_reason\":%u,\"credits\":%u,\"max_credits\":%u}\n",
    p->radio_ready ? "true" : "false",
    p->advertising ? "true" : "false",
    bonded ? "true" : "false",
    local_mac, (unsigned)p->last_smp_err, (unsigned)p->last_disc_reason, (unsigned)p->credits_avail, (unsigned)p->max_credits_seen);
  return (n > 0 && (size_t)n < cap) ? (size_t)n : 0;
}

static void ipc_client_close(struct ipc_client *c)
{
  if (c->fd >= 0) close(c->fd);
  c->fd     = -1;
  c->rx_len = 0;
  c->tx_len = 0;
}

static void ipc_client_flush(struct ipc_client *c)
{
  if (c->fd < 0 || c->tx_len == 0) return;
  ssize_t n = send(c->fd, c->tx_buf, c->tx_len, 0);
  if (n > 0) {
    size_t rem = c->tx_len - (size_t)n;
    if (rem > 0) memmove(c->tx_buf, c->tx_buf + n, rem);
    c->tx_len = rem;
  } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
    ipc_client_close(c);
  }
}

static void ipc_client_queue(struct ipc_client *c, const char *line, size_t len)
{
  if (c->fd < 0 || len == 0) return;
  if (c->tx_len + len > sizeof c->tx_buf) {
    ipc_client_close(c);
    return;
  }
  memcpy(c->tx_buf + c->tx_len, line, len);
  c->tx_len += len;
  ipc_client_flush(c);
}

static void ipc_broadcast(struct daemon_ctx *d, const char *line, size_t len)
{
  if (d->test_ipc_hook) d->test_ipc_hook(d->test_ipc_user, line);
  for (size_t i = 0; i < BT_MAX_IPC_CLIENTS; i++) {
    if (d->clients[i].fd >= 0) ipc_client_queue(&d->clients[i], line, len);
  }
}

/* Protocol -> IPC JSON event callbacks */
static void on_proto_ble_state(void *user)
{
  struct daemon_ctx *d = (struct daemon_ctx *)user;
  char line[384];
  size_t len = format_ble_state_json(&d->proto, line, sizeof line);
  if (len > 0) ipc_broadcast(d, line, len);
}

static void on_proto_ancs(void *user, const struct bt_ancs_event *ev)
{
  struct daemon_ctx *d = (struct daemon_ctx *)user;
  char app_e[256], title_e[256], sub_e[256], body_e[768], line[1600];
  json_escape_str(app_e,   sizeof app_e,   ev->app);
  json_escape_str(title_e, sizeof title_e, ev->title);
  json_escape_str(sub_e,   sizeof sub_e,   ev->subtitle);
  json_escape_str(body_e,  sizeof body_e,  ev->body);

  int n = snprintf(line, sizeof line,
    "{\"event\":\"ancs\",\"uid\":%u,\"category\":%u,\"app\":\"%s\",\"title\":\"%s\","
    "\"subtitle\":\"%s\",\"body\":\"%s\",\"incoming_call\":%s,\"positive\":%s,\"negative\":%s}\n",
    ev->uid, (unsigned)ev->category, app_e, title_e, sub_e, body_e,
    ev->incoming_call ? "true" : "false",
    ev->positive ? "true" : "false",
    ev->negative ? "true" : "false");
  if (n > 0 && (size_t)n < sizeof line) ipc_broadcast(d, line, (size_t)n);
}

static void on_proto_ancs_removed(void *user, uint32_t uid)
{
  struct daemon_ctx *d = (struct daemon_ctx *)user;
  char line[128];
  int n = snprintf(line, sizeof line, "{\"event\":\"ancs_removed\",\"uid\":%u}\n", uid);
  if (n > 0 && (size_t)n < sizeof line) ipc_broadcast(d, line, (size_t)n);
}

static void on_proto_ams(void *user, const struct bt_ams_event *ev)
{
  struct daemon_ctx *d = (struct daemon_ctx *)user;
  char title_e[384], artist_e[384], app_e[256], line[1200];
  json_escape_str(title_e,  sizeof title_e,  ev->title);
  json_escape_str(artist_e, sizeof artist_e, ev->artist);
  json_escape_str(app_e,    sizeof app_e,    ev->app);

  int n = snprintf(line, sizeof line,
    "{\"event\":\"ams\",\"playing\":%s,\"title\":\"%s\",\"artist\":\"%s\",\"app\":\"%s\"}\n",
    ev->playing ? "true" : "false", title_e, artist_e, app_e);
  if (n > 0 && (size_t)n < sizeof line) ipc_broadcast(d, line, (size_t)n);
}

static void daemon_handle_ipc_command(struct daemon_ctx *d, const char *line)
{
  char cmd[32];
  if (!json_get_string(line, "cmd", cmd, sizeof cmd)) return;

  if (strcmp(cmd, "mouse") == 0) {
    int64_t dx = 0, dy = 0, buttons = 0, wheel = 0;
    (void)json_get_int64(line, "dx", &dx);
    (void)json_get_int64(line, "dy", &dy);
    (void)json_get_int64(line, "buttons", &buttons);
    (void)json_get_int64(line, "wheel", &wheel);
    int16_t cdx = bt_clamp_i16((int32_t)dx, -2047, 2047);
    int16_t cdy = bt_clamp_i16((int32_t)dy, -2047, 2047);
    int8_t  cwh = (int8_t)bt_clamp_i16((int32_t)wheel, -127, 127);
    bt_gatt_notify_mouse(&d->proto.gatt, (uint8_t)(buttons & 0x07), cdx, cdy, cwh);
  } else if (strcmp(cmd, "key") == 0) {
    int64_t mods = 0;
    uint8_t keys[6] = {0};
    (void)json_get_int64(line, "mods", &mods);
    (void)json_get_u8_array6(line, "keys", keys);
    bt_gatt_notify_keyboard(&d->proto.gatt, (uint8_t)(mods & 0xff), keys);
  } else if (strcmp(cmd, "consumer") == 0) {
    int64_t usage = 0;
    bool auto_rel = true;
    if (!json_get_int64(line, "usage", &usage)) return;
    (void)json_get_bool(line, "release", &auto_rel);
    bt_gatt_notify_consumer(&d->proto.gatt, (uint16_t)(usage & 0x03ff), auto_rel);
  } else if (strcmp(cmd, "ancs_action") == 0) {
    int64_t uid = 0;
    bool positive = true;
    if (!json_get_int64(line, "uid", &uid)) return;
    (void)json_get_bool(line, "positive", &positive);
    bt_gatt_send_ancs_action(&d->proto.gatt, (uint32_t)uid, positive);
  } else if (strcmp(cmd, "ams_cmd") == 0) {
    int64_t id = 0;
    if (!json_get_int64(line, "id", &id)) return;
    bt_gatt_send_ams_cmd(&d->proto.gatt, (uint8_t)(id & 0xff));
  }
}

static bool     gTraceEnabled  = false;
static unsigned gTracePktCount = 0;
static void trace_pkt(const char *tag, uint8_t type, const uint8_t *buf, size_t len, int rc, uint8_t cred)
{
  if (!gTraceEnabled || gTracePktCount >= 250u) return;
  gTracePktCount++;
  FILE *fp = fopen("/tmp/erhai-bt-trace.log", "a");
  if (!fp) return;
  char hex[196];
  size_t pos = 0, lim = len < 48u ? len : 48u;
  for (size_t i = 0; i < lim && pos + 4u < sizeof hex; i++) {
    pos += (size_t)snprintf(hex + pos, sizeof(hex) - pos, "%02x", buf[i]);
  }
  hex[pos] = '\0';
  fprintf(fp, "[%s] type=0x%02x len=%zu rc=%d cred=%u hex=%s%s\n",
          tag, (unsigned)type, len, rc, (unsigned)cred, hex, len > lim ? "..." : "");
  fclose(fp);
}

/* ------------------------------------------------------------------------- Kernel kern_ctl / Mock-TCP Transport */
static int daemon_wire_tx(void *user, uint8_t msg_type, const uint8_t *payload, uint16_t payload_len)
{
  struct daemon_ctx *d = (struct daemon_ctx *)user;
  if (d->coproc_fd < 0) return -ENOTCONN;
  if (payload_len > ERHAI_BT_COPROC_MAX_PAYLOAD) return -EMSGSIZE;

  uint8_t pkt[sizeof(struct erhai_bt_coproc_hdr) + ERHAI_BT_COPROC_MAX_PAYLOAD];
  struct erhai_bt_coproc_hdr hdr = {
    .type        = msg_type,
    .flags       = 0u,
    .payload_len = payload_len,
  };
  memcpy(pkt, &hdr, sizeof hdr);
  if (payload_len && payload) memcpy(pkt + sizeof hdr, payload, payload_len);
  size_t total = sizeof(hdr) + payload_len;

  ssize_t n = send(d->coproc_fd, pkt, total, 0);
  if (n == (ssize_t)total) {
    if (d->mock_tcp_port == 0u) trace_pkt("TX_OK", msg_type, payload, payload_len, 0, d->proto.credits_avail);
    return 0;
  }
  int err = (n < 0) ? errno : EIO;
  if (d->mock_tcp_port == 0u) trace_pkt("TX_ERR", msg_type, payload, payload_len, -err, d->proto.credits_avail);
  if (err != ENOBUFS && err != EAGAIN && err != EWOULDBLOCK && err != EINTR) {
    log_msg("coproc socket send error (%s); reconnecting", strerror(err));
    close(d->coproc_fd);
    d->coproc_fd = -1;
    d->next_reconnect_ms = d->proto.now_ms + 2000u;
  }
  return -err;
}

static void daemon_dispatch_wire_msg(struct daemon_ctx *d, uint8_t type, const uint8_t *payload, uint16_t plen)
{
  if (d->mock_tcp_port == 0u) trace_pkt("RX", type, payload, plen, 0, d->proto.credits_avail);
  if (type == ERHAI_BT_COPROC_MSG_STATE) {
    if (plen < sizeof(struct erhai_bt_coproc_state)) return;
    struct erhai_bt_coproc_state st;
    memcpy(&st, payload, sizeof st);
    bt_proto_on_state_msg(&d->proto, &st);
  } else if (type == ERHAI_BT_COPROC_MSG_H4_EVT) {
    bt_proto_on_hci_evt(&d->proto, payload, plen);
  } else if (type == ERHAI_BT_COPROC_MSG_H4_ACL) {
    bt_proto_on_acl_rx(&d->proto, payload, plen);
  }
}

static int open_coproc_transport(const struct daemon_ctx *d)
{
  if (d->mock_tcp_port != 0u) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -errno;
    int one = 1;
    (void)setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof sin);
    sin.sin_family      = AF_INET;
    sin.sin_port        = htons(d->mock_tcp_port);
    sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, (struct sockaddr *)&sin, sizeof sin) != 0) {
      int e = errno;
      close(s);
      return -e;
    }
    (void)set_nonblock_cloexec(s);
    return s;
  }

#ifdef __APPLE__
  int s = socket(PF_SYSTEM, SOCK_DGRAM, SYSPROTO_CONTROL);
  if (s < 0) return -errno;
  struct ctl_info info;
  memset(&info, 0, sizeof info);
  snprintf(info.ctl_name, sizeof info.ctl_name, "%s", ERHAI_BT_COPROC_CONTROL);
  if (ioctl(s, CTLIOCGINFO, &info) != 0) {
    int e = errno;
    close(s);
    return -e;
  }
  struct sockaddr_ctl addr;
  memset(&addr, 0, sizeof addr);
  addr.sc_len     = sizeof addr;
  addr.sc_family  = AF_SYSTEM;
  addr.ss_sysaddr = AF_SYS_CONTROL;
  addr.sc_id      = info.ctl_id;
  addr.sc_unit    = 0;
  if (connect(s, (struct sockaddr *)&addr, sizeof addr) != 0) {
    int e = errno;
    close(s);
    return -e;
  }
  (void)set_nonblock_cloexec(s);
  return s;
#else
  return -ENOTSUP;
#endif
}

static void daemon_on_coproc_readable(struct daemon_ctx *d)
{
  if (d->coproc_fd < 0) return;

  if (d->mock_tcp_port != 0u) {
    /* Stream-framed mock TCP transport */
    for (;;) {
      size_t space = sizeof(d->mock_rx_buf) - d->mock_rx_len;
      if (space == 0) { d->mock_rx_len = 0; space = sizeof(d->mock_rx_buf); }
      ssize_t n = recv(d->coproc_fd, d->mock_rx_buf + d->mock_rx_len, space, 0);
      if (n > 0) {
        d->mock_rx_len += (size_t)n;
        size_t off = 0;
        while (d->mock_rx_len - off >= sizeof(struct erhai_bt_coproc_hdr)) {
          struct erhai_bt_coproc_hdr hdr;
          memcpy(&hdr, d->mock_rx_buf + off, sizeof hdr);
          if (hdr.payload_len > ERHAI_BT_COPROC_MAX_PAYLOAD) {
            close(d->coproc_fd);
            d->coproc_fd = -1;
            d->mock_rx_len = 0;
            return;
          }
          size_t frame_len = sizeof(hdr) + hdr.payload_len;
          if (d->mock_rx_len - off < frame_len) break;
          daemon_dispatch_wire_msg(d, hdr.type, d->mock_rx_buf + off + sizeof(hdr), hdr.payload_len);
          off += frame_len;
        }
        if (off > 0) {
          size_t rem = d->mock_rx_len - off;
          if (rem > 0) memmove(d->mock_rx_buf, d->mock_rx_buf + off, rem);
          d->mock_rx_len = rem;
        }
      } else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
        log_msg("mock-tcp disconnected; retrying in 2s");
        close(d->coproc_fd);
        d->coproc_fd = -1;
        d->mock_rx_len = 0;
        struct erhai_bt_coproc_state down = {0};
        down.conn_handle = ERHAI_BT_COPROC_NO_HANDLE;
        bt_proto_on_state_msg(&d->proto, &down);
        d->next_reconnect_ms = d->proto.now_ms + 2000u;
        return;
      } else {
        break;
      }
    }
    bt_proto_pump_acl_tx(&d->proto);
    return;
  }

  /* Datagram-framed macOS kern_ctl socket: drain all pending datagrams before pumping TX */
  uint8_t pkt[sizeof(struct erhai_bt_coproc_hdr) + ERHAI_BT_COPROC_MAX_PAYLOAD];
  for (;;) {
    ssize_t n = recv(d->coproc_fd, pkt, sizeof pkt, 0);
    if (n >= (ssize_t)sizeof(struct erhai_bt_coproc_hdr)) {
      struct erhai_bt_coproc_hdr hdr;
      memcpy(&hdr, pkt, sizeof hdr);
      if (hdr.payload_len <= ERHAI_BT_COPROC_MAX_PAYLOAD &&
          sizeof(hdr) + hdr.payload_len <= (size_t)n) {
        daemon_dispatch_wire_msg(d, hdr.type, pkt + sizeof(hdr), hdr.payload_len);
      }
    } else if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
      log_msg("kern_ctl port closed; retrying in 2s");
      close(d->coproc_fd);
      d->coproc_fd = -1;
      struct erhai_bt_coproc_state down = {0};
      down.conn_handle = ERHAI_BT_COPROC_NO_HANDLE;
      bt_proto_on_state_msg(&d->proto, &down);
      d->next_reconnect_ms = d->proto.now_ms + 2000u;
      return;
    } else {
      break;
    }
  }
  bt_proto_pump_acl_tx(&d->proto);
}

static int open_ipc_server(uint16_t port)
{
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return -errno;
  int one = 1;
  (void)setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in sin;
  memset(&sin, 0, sizeof sin);
  sin.sin_family      = AF_INET;
  sin.sin_port        = htons(port);
  sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* Strictly 127.0.0.1 loopback only! */
  if (bind(s, (struct sockaddr *)&sin, sizeof sin) != 0) {
    int e = errno;
    close(s);
    return -e;
  }
  if (listen(s, 16) != 0) {
    int e = errno;
    close(s);
    return -e;
  }
  (void)set_nonblock_cloexec(s);
  return s;
}

static void daemon_accept_ipc(struct daemon_ctx *d)
{
  for (;;) {
    struct sockaddr_in peer;
    socklen_t plen = sizeof peer;
    int cfd = accept(d->ipc_listen_fd, (struct sockaddr *)&peer, &plen);
    if (cfd < 0) break;
    int one = 1;
    (void)setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    (void)set_nonblock_cloexec(cfd);

    int slot = -1;
    for (int i = 0; i < (int)BT_MAX_IPC_CLIENTS; i++) {
      if (d->clients[i].fd < 0) { slot = i; break; }
    }
    if (slot < 0) {
      close(cfd);
      continue;
    }
    d->clients[slot].fd     = cfd;
    d->clients[slot].rx_len = 0;
    d->clients[slot].tx_len = 0;

    /* Push current ble_state immediately on IPC client connect */
    char st_line[384];
    size_t slen = format_ble_state_json(&d->proto, st_line, sizeof st_line);
    if (slen > 0) ipc_client_queue(&d->clients[slot], st_line, slen);
  }
}

static void daemon_read_ipc_client(struct daemon_ctx *d, struct ipc_client *c)
{
  if (c->fd < 0) return;
  for (;;) {
    if (c->rx_len >= sizeof(c->rx_buf) - 1u) {
      /* Discard oversized malformed line */
      c->rx_len = 0;
    }
    ssize_t n = recv(c->fd, c->rx_buf + c->rx_len, sizeof(c->rx_buf) - 1u - c->rx_len, 0);
    if (n > 0) {
      c->rx_len += (size_t)n;
      c->rx_buf[c->rx_len] = '\0';
      size_t start = 0;
      for (size_t i = 0; i < c->rx_len; i++) {
        if (c->rx_buf[i] == '\n') {
          c->rx_buf[i] = '\0';
          if (i > start && c->rx_buf[i - 1u] == '\r') c->rx_buf[i - 1u] = '\0';
          if (c->rx_buf[start] != '\0') daemon_handle_ipc_command(d, c->rx_buf + start);
          start = i + 1u;
        }
      }
      if (start > 0) {
        size_t rem = c->rx_len - start;
        if (rem > 0) memmove(c->rx_buf, c->rx_buf + start, rem);
        c->rx_len = rem;
      }
    } else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
      ipc_client_close(c);
      return;
    } else {
      break;
    }
  }
}

static void daemon_init(struct daemon_ctx *d, const char *state_file, bool persist_enabled,
                        uint16_t ipc_port, uint16_t mock_tcp_port, bool use_h4_prefix)
{
  memset(d, 0, sizeof *d);
  d->coproc_fd     = -1;
  d->ipc_listen_fd = -1;
  d->ipc_port      = ipc_port;
  d->mock_tcp_port = mock_tcp_port;
  for (size_t i = 0; i < BT_MAX_IPC_CLIENTS; i++) d->clients[i].fd = -1;

  bt_proto_init(&d->proto, state_file, persist_enabled);
  d->proto.use_h4_prefix       = use_h4_prefix;
  d->proto.cb_user             = d;
  d->proto.wire_tx             = daemon_wire_tx;
  d->proto.on_ble_state        = on_proto_ble_state;
  d->proto.gatt.on_ancs        = on_proto_ancs;
  d->proto.gatt.on_ancs_removed= on_proto_ancs_removed;
  d->proto.gatt.on_ams         = on_proto_ams;
}

static int run_daemon(struct daemon_ctx *d)
{
  d->ipc_listen_fd = open_ipc_server(d->ipc_port);
  if (d->ipc_listen_fd < 0) {
    log_msg("failed to bind IPC 127.0.0.1:%u (%s)", d->ipc_port, strerror(-d->ipc_listen_fd));
    return 1;
  }
  char mac_str[18];
  bt_format_addr_colon(d->proto.store.local_addr_le, mac_str);
  log_msg("listening on 127.0.0.1:%u (BLE static random MAC %s)", d->ipc_port, mac_str);

  uint32_t connect_tries = 0;
  while (!gStop) {
    uint64_t now = monotonic_ms();
    d->proto.now_ms = now;

    if (d->coproc_fd < 0 && now >= d->next_reconnect_ms) {
      int s = open_coproc_transport(d);
      if (s >= 0) {
        d->coproc_fd = s;
        d->mock_rx_len = 0;
        connect_tries = 0;
        log_msg("connected to %s", d->mock_tcp_port ? "mock-tcp transport" : ERHAI_BT_COPROC_CONTROL);
        (void)daemon_wire_tx(d, ERHAI_BT_COPROC_MSG_QUERY, NULL, 0);
      } else {
        if (connect_tries % 30u == 0u) {
          log_msg("waiting for %s (%s)", d->mock_tcp_port ? "mock-tcp" : ERHAI_BT_COPROC_CONTROL, strerror(-s));
        }
        connect_tries++;
        d->next_reconnect_ms = now + 2000u;
      }
    }

    bt_proto_tick(&d->proto, now);

    int timeout_ms = 500;
    if (d->coproc_fd < 0 && d->next_reconnect_ms > now) {
      uint64_t diff = d->next_reconnect_ms - now;
      if (diff < (uint64_t)timeout_ms) timeout_ms = (int)diff;
    }
    if (d->proto.connected && !d->proto.encrypted && !d->proto.security_req_sent &&
        d->proto.smp.state == BT_SMP_IDLE) {
      uint64_t diff = (d->proto.security_req_due_ms > now) ? (d->proto.security_req_due_ms - now) : 0u;
      if (diff < (uint64_t)timeout_ms) timeout_ms = (int)diff;
    }

    struct pollfd pfds[2 + BT_MAX_IPC_CLIENTS];
    int map_client[2 + BT_MAX_IPC_CLIENTS];
    nfds_t nfds = 0;

    pfds[nfds].fd      = d->ipc_listen_fd;
    pfds[nfds].events  = POLLIN;
    pfds[nfds].revents = 0;
    map_client[nfds++] = -2;

    if (d->coproc_fd >= 0) {
      pfds[nfds].fd      = d->coproc_fd;
      pfds[nfds].events  = POLLIN;
      pfds[nfds].revents = 0;
      map_client[nfds++] = -1;
    }

    for (int i = 0; i < (int)BT_MAX_IPC_CLIENTS; i++) {
      if (d->clients[i].fd >= 0) {
        pfds[nfds].fd      = d->clients[i].fd;
        pfds[nfds].events  = (short)(POLLIN | (d->clients[i].tx_len > 0 ? POLLOUT : 0));
        pfds[nfds].revents = 0;
        map_client[nfds++] = i;
      }
    }

    int prc = poll(pfds, nfds, timeout_ms);
    if (prc < 0) {
      if (errno == EINTR) continue;
      break;
    }

    d->proto.now_ms = monotonic_ms();
    for (nfds_t i = 0; i < nfds; i++) {
      short rev = pfds[i].revents;
      if (!rev) continue;
      int tag = map_client[i];
      if (tag == -2) {
        daemon_accept_ipc(d);
      } else if (tag == -1) {
        daemon_on_coproc_readable(d);
      } else if (tag >= 0) {
        struct ipc_client *c = &d->clients[tag];
        if (rev & (POLLERR | POLLHUP | POLLNVAL)) {
          if (rev & POLLIN) daemon_read_ipc_client(d, c);
          ipc_client_close(c);
        } else {
          if (rev & POLLIN)  daemon_read_ipc_client(d, c);
          if (rev & POLLOUT) ipc_client_flush(c);
        }
      }
    }
  }

  for (size_t i = 0; i < BT_MAX_IPC_CLIENTS; i++) ipc_client_close(&d->clients[i]);
  if (d->ipc_listen_fd >= 0) close(d->ipc_listen_fd);
  if (d->coproc_fd >= 0)     close(d->coproc_fd);
  return 0;
}

/* ========================================================================= Comprehensive Self-Test (--self-test) */
struct selftest_harness {
  struct daemon_ctx d;

  /* Captured wire frames sent by erhai-bt-coproc */
  uint8_t  cmd_log_op_count;
  uint16_t cmd_log_ops[32];
  uint8_t  last_cmd_params[64];
  uint8_t  last_cmd_plen;

  /* Reassembled L2CAP PDUs emitted by erhai-bt-coproc over MSG_H4_ACL_TX */
  uint8_t  tx_reasm_buf[1024];
  size_t   tx_reasm_have;
  size_t   tx_reasm_need;
  uint16_t l2cap_cids[32];
  uint8_t  l2cap_pdus[32][300];
  size_t   l2cap_lens[32];
  size_t   l2cap_count;
  size_t   raw_acl_frags;

  /* Captured IPC JSON lines emitted by erhai-bt-coproc */
  char     ipc_lines[16][1024];
  size_t   ipc_count;
};

static int selftest_wire_tx(void *user, uint8_t msg_type, const uint8_t *payload, uint16_t plen)
{
  struct daemon_ctx *d = (struct daemon_ctx *)user;
  struct selftest_harness *h = (struct selftest_harness *)d->test_ipc_user;

  if (msg_type == ERHAI_BT_COPROC_MSG_H4_CMD) {
    if (plen < 4u || payload[0] != 0x01u) return -EINVAL;
    uint16_t op = bt_get_le16(payload + 1);
    uint8_t  cl = payload[3];
    if (4u + cl != plen) return -EINVAL;
    if (h->cmd_log_op_count < 32u) h->cmd_log_ops[h->cmd_log_op_count++] = op;
    h->last_cmd_plen = cl;
    if (cl <= sizeof h->last_cmd_params) memcpy(h->last_cmd_params, payload + 4, cl);
    return 0;
  }

  if (msg_type == ERHAI_BT_COPROC_MSG_H4_ACL_TX) {
    if (plen < 5u || payload[0] != 0x02u) return -EINVAL;
    uint16_t hf   = bt_get_le16(payload + 1);
    uint16_t alen = bt_get_le16(payload + 3);
    if (5u + alen != plen) return -EINVAL;
    uint8_t pb = (uint8_t)((hf >> 12) & 0x03u);
    const uint8_t *adata = payload + 5;
    h->raw_acl_frags++;

    if (pb == 0x00u) {
      if (alen < 4u) return -EINVAL;
      uint16_t l2_len = bt_get_le16(adata);
      h->tx_reasm_need = 4u + (size_t)l2_len;
      memcpy(h->tx_reasm_buf, adata, alen);
      h->tx_reasm_have = alen;
    } else if (pb == 0x01u) {
      memcpy(h->tx_reasm_buf + h->tx_reasm_have, adata, alen);
      h->tx_reasm_have += alen;
    } else {
      return -EINVAL;
    }

    if (h->tx_reasm_have == h->tx_reasm_need && h->l2cap_count < 32u) {
      uint16_t l2_len = bt_get_le16(h->tx_reasm_buf);
      uint16_t cid    = bt_get_le16(h->tx_reasm_buf + 2);
      if (l2_len <= sizeof(h->l2cap_pdus[0])) {
        size_t idx = h->l2cap_count++;
        h->l2cap_cids[idx] = cid;
        h->l2cap_lens[idx] = l2_len;
        memcpy(h->l2cap_pdus[idx], h->tx_reasm_buf + 4, l2_len);
      }
      h->tx_reasm_have = 0;
      h->tx_reasm_need = 0;
    }
    return 0;
  }
  return 0;
}

static void selftest_ipc_hook(void *user, const char *json_line)
{
  struct selftest_harness *h = (struct selftest_harness *)user;
  if (h->ipc_count < 16u) {
    snprintf(h->ipc_lines[h->ipc_count++], sizeof(h->ipc_lines[0]), "%s", json_line);
  }
}

static void selftest_ack_all_cmds(struct selftest_harness *h, uint8_t first_2035_status)
{
  bool used_err = false;
  while (h->d.proto.cmd_inflight) {
    uint16_t op = h->d.proto.inflight_opcode;
    uint8_t st = 0x00u;
    if (op == 0x2035u && first_2035_status != 0x00u && !used_err) {
      st = first_2035_status;
      used_err = true;
    }
    uint8_t ev[7] = { 0x04u, 0x0eu, 0x04u, 0x01u, (uint8_t)(op & 0xffu), (uint8_t)(op >> 8), st };
    bt_proto_on_hci_evt(&h->d.proto, ev, sizeof ev);
  }
}

static void selftest_replenish_credits(struct selftest_harness *h, uint8_t credits)
{
  struct erhai_bt_coproc_state st;
  memset(&st, 0, sizeof st);
  st.radio_ready    = 1u;
  st.connected      = h->d.proto.connected ? 1u : 0u;
  st.conn_handle    = h->d.proto.conn_handle;
  st.peer_addr_type = h->d.proto.peer_addr_type;
  memcpy(st.peer_addr, h->d.proto.peer_addr_le, 6);
  st.credits_avail  = credits;
  st.adv_reset_seq  = h->d.proto.last_adv_reset_seq;
  bt_proto_on_state_msg(&h->d.proto, &st);
}

/* Send an L2CAP PDU from simulated iPhone Central -> Peripheral fragmented at 27-byte ACL MTU */
static void selftest_inject_central_l2cap(struct selftest_harness *h, uint16_t cid,
                                          const uint8_t *pdu, size_t len, size_t frag_mtu)
{
  uint8_t l2[600];
  bt_put_le16(l2, (uint16_t)len);
  bt_put_le16(l2 + 2, cid);
  if (len) memcpy(l2 + 4, pdu, len);
  size_t total = 4u + len, off = 0;
  bool first = true;
  while (off < total) {
    size_t chunk = (total - off) < frag_mtu ? (total - off) : frag_mtu;
    uint8_t acl[300];
    acl[0] = 0x02u; /* H4 ACL */
    uint16_t hf = (uint16_t)(h->d.proto.conn_handle | ((first ? 0x02u : 0x01u) << 12));
    bt_put_le16(acl + 1, hf);
    bt_put_le16(acl + 3, (uint16_t)chunk);
    memcpy(acl + 5, l2 + off, chunk);
    bt_proto_on_acl_rx(&h->d.proto, acl, 5u + chunk);
    off += chunk;
    first = false;
  }
}

#define ST_CHECK(cond, msg) do { \
  if (!(cond)) { \
    fprintf(stderr, "SELF-TEST FAIL [line %d]: %s\n", __LINE__, (msg)); \
    unlink(tmp_state); \
    free(H); \
    return 1; \
  } \
} while (0)

static int run_self_test(void)
{
  setvbuf(stdout, NULL, _IONBF, 0);
  printf("erhai-bt-coproc self-test: verifying BT Core Spec Vol 3 Part H Appendix D & full Continuity stack...\n");
  if (!bt_crypto_self_test()) {
    fprintf(stderr, "SELF-TEST FAIL: Appendix D cryptographic test vectors failed\n");
    return 1;
  }
  printf("  [PASS] Crypto vectors: AES-128-CMAC, P-256 ECDH, f4, f5, f6, g2, c1, s1, ah (RPA)\n");

  char tmp_state[128];
  snprintf(tmp_state, sizeof tmp_state, "/tmp/erhai-bt-coproc-selftest-%d.dat", (int)getpid());
  unlink(tmp_state);

  struct selftest_harness *H = (struct selftest_harness *)calloc(1, sizeof(*H));
  if (!H) return 1;

  daemon_init(&H->d, tmp_state, true, ERHAI_BT_COPROC_IPC_PORT, 0, true);
  H->d.proto.wire_tx = selftest_wire_tx;
  H->d.test_ipc_hook = selftest_ipc_hook;
  H->d.test_ipc_user = H;

  /* Verify static random MAC C0:E2:48:xx:xx:xx top 2 bits == 0b11 */
  ST_CHECK((H->d.proto.store.local_addr_le[5] & 0xc0u) == 0xc0u, "Static random MAC top 2 bits must be 0b11");
  ST_CHECK(H->d.proto.store.local_addr_le[5] == 0xc0u &&
           H->d.proto.store.local_addr_le[4] == 0xe2u &&
           H->d.proto.store.local_addr_le[3] == 0x48u, "Static random MAC prefix C0:E2:48");

  /* 1. Test Extended Advertising + WCN7860 0x2035 pre-creation 0x42 replay */
  struct erhai_bt_coproc_state st = {
    .radio_ready    = 1u,
    .connected      = 0u,
    .conn_handle    = ERHAI_BT_COPROC_NO_HANDLE,
    .peer_addr_type = 0u,
    .peer_addr      = {0},
    .credits_avail  = 0u,
    .adv_reset_seq  = 1u,
  };
  bt_proto_on_state_msg(&H->d.proto, &st);
  selftest_ack_all_cmds(H, 0x42u); /* Simulate WCN7860 returning 0x42 on first 0x2035 before 0x2036 creates set 0x0f */
  ST_CHECK(H->cmd_log_op_count == 6u, "Expected 0x2035, 0x2036, replayed-0x2035, 0x2037, 0x2038, 0x2039");
  ST_CHECK(H->cmd_log_ops[0] == 0x2035u && H->cmd_log_ops[1] == 0x2036u &&
           H->cmd_log_ops[2] == 0x2035u && H->cmd_log_ops[3] == 0x2037u &&
           H->cmd_log_ops[4] == 0x2038u && H->cmd_log_ops[5] == 0x2039u, "Extended Advertising opcode order");
  ST_CHECK(H->d.proto.advertising, "Daemon marked advertising active after 0x2039");

  /* Verify clean 5-command sequence when set 0x0f already exists (adv_reset_seq increment) */
  H->cmd_log_op_count = 0;
  st.adv_reset_seq = 2u;
  bt_proto_on_state_msg(&H->d.proto, &st);
  selftest_ack_all_cmds(H, 0x00u);
  ST_CHECK(H->cmd_log_op_count == 5u && H->cmd_log_ops[0] == 0x2035u && H->cmd_log_ops[4] == 0x2039u,
           "adv_reset_seq increment re-programs 5-command Extended Advertising set");
  printf("  [PASS] BLE Extended Advertising (Adv_Handle=0x0f, Props=0x0013 Legacy ADV_IND, ANCS solicitation)\n");

  /* 2. Simulate iPhone 17 Pro BLE connection (with initial RPA1 derived from iPhone's IRK!) */
  static const uint8_t kIphoneIrkBe[16] = {
    0xec,0x02,0x34,0xa3,0x57,0xc8,0xad,0x05,0x34,0x10,0x10,0xa6,0x0a,0x39,0x7d,0x9b
  };
  uint8_t iphone_irk_le[16];
  bt_rev_copy(iphone_irk_le, kIphoneIrkBe, 16);
  const uint8_t iphone_rpa1_le[6] = { 0xaa, 0xfb, 0x0d, 0x94, 0x81, 0x70 }; /* Valid RPA for kIphoneIrkBe */
  const uint8_t iphone_id_le[6]   = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };

  H->cmd_log_op_count = 0;
  H->l2cap_count = 0;
  H->d.proto.now_ms = 1000u;
  /* Simulate real WCN7860 hardware Resolving List: 0x3e/0x0a reports Peer_Address_Type=0x02 (Resolved Public Identity)
   * while prm[18..23] carries the actual over-the-air Peer_Resolvable_Private_Address used by iOS in SMP f5/f6! */
  uint8_t ev_enh_conn[34];
  memset(ev_enh_conn, 0, sizeof ev_enh_conn);
  ev_enh_conn[0] = 0x04u;
  ev_enh_conn[1] = 0x3eu;
  ev_enh_conn[2] = 31u;
  ev_enh_conn[3] = 0x0au; /* LE Enhanced Connection Complete */
  ev_enh_conn[4] = 0x00u; /* Status = Success */
  ev_enh_conn[5] = 0x40u; ev_enh_conn[6] = 0x00u; /* Handle = 0x0040 */
  ev_enh_conn[7] = 0x01u; /* Role = Peripheral */
  ev_enh_conn[8] = 0x02u; /* Peer_Address_Type = Public Identity (resolved by WCN7860 RL!) */
  memcpy(ev_enh_conn + 9,  iphone_id_le,   6); /* Peer_Address = Public Identity */
  memcpy(ev_enh_conn + 21, iphone_rpa1_le, 6); /* Peer_Resolvable_Private_Address = OTA RPA! */
  H->d.proto.credits_avail = 2u;
  bt_proto_on_hci_evt(&H->d.proto, ev_enh_conn, sizeof ev_enh_conn);
  st.connected      = 1u;
  st.conn_handle    = 0x0040u;
  st.peer_addr_type = 0x02u;
  memcpy(st.peer_addr, iphone_id_le, 6);
  st.credits_avail  = 2u;
  bt_proto_on_state_msg(&H->d.proto, &st);
  selftest_ack_all_cmds(H, 0x00u);
  ST_CHECK(H->cmd_log_op_count == 1u && H->cmd_log_ops[0] == 0x2022u, "Sent 0x2022 LE Set Data Length (251, 2120)");

  /* Verify 0x3e/0x06 LE Remote Connection Parameter Request -> 0x2020 Reply */
  H->cmd_log_op_count = 0;
  const uint8_t ev_conn_param[] = {
    0x04u, 0x3eu, 0x0bu, 0x06u, 0x40u, 0x00u, 0x0cu, 0x00u, 0x18u, 0x00u, 0x00u, 0x00u, 0xc8u, 0x00u
  };
  bt_proto_on_hci_evt(&H->d.proto, ev_conn_param, sizeof ev_conn_param);
  selftest_ack_all_cmds(H, 0x00u);
  ST_CHECK(H->cmd_log_op_count == 1u && H->cmd_log_ops[0] == 0x2020u, "Replied 0x2020 Remote Connection Parameter");

  /* Verify 300ms SMP Security Request (0x0B, AuthReq=0x09) */
  bt_proto_tick(&H->d.proto, 1305u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_cids[0] == BT_L2CAP_CID_SMP &&
           H->l2cap_lens[0] == 2u && H->l2cap_pdus[0][0] == 0x0bu && H->l2cap_pdus[0][1] == 0x09u,
           "Sent 300ms SMP Security Request (0x0B, AuthReq=0x09)");

  /* Verify unencrypted HOGP Report Map read triggers Insufficient Authentication (0x05) */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  const uint8_t att_read_map[] = { BT_ATT_OP_READ_REQ, (uint8_t)H_HID_MAP_VAL, 0x00u };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, att_read_map, sizeof att_read_map, 27u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_ERROR_RSP &&
           H->l2cap_pdus[0][4] == BT_ATT_ERR_INSUFF_AUTHEN,
           "Unencrypted 0x2A4B Report Map read returns 0x05 Insufficient Authentication");

  /* 3. Full Fragmented L2CAP (27-byte MTU, 2 reserved LE credits!) SMP LE Secure Connections Just-Works Handshake */
  H->l2cap_count = 0;
  H->raw_acl_frags = 0;
  selftest_replenish_credits(H, 2u);

  const uint8_t preq[7] = { 0x01u, 0x04u /* KeyboardDisplay */, 0x00u, 0x2du /* Bond|MITM|SC|CTKD */, 0x10u, 0x0fu, 0x0fu };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_SMP, preq, sizeof preq, 27u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_cids[0] == BT_L2CAP_CID_SMP &&
           H->l2cap_pdus[0][0] == 0x02u && H->l2cap_pdus[0][1] == 0x03u && H->l2cap_pdus[0][3] == 0x09u,
           "SMP Pairing Response (IO=0x03 NoInputNoOutput, AuthReq=0x09)");
  uint8_t pres_copy[7];
  memcpy(pres_copy, H->l2cap_pdus[0], 7);

  /* Central generates P-256 keypair & sends 65-byte Public Key fragmented over 27-byte ACL MTU! */
  uint8_t priv_a_be[32], pka_be[64], pka_pdu[65];
  ST_CHECK(bt_p256_generate_keypair_be(priv_a_be, pka_be), "Central P-256 keygen");
  pka_pdu[0] = BT_SMP_CMD_PUBLIC_KEY;
  bt_rev_copy(pka_pdu + 1,  pka_be,      32);
  bt_rev_copy(pka_pdu + 33, pka_be + 32, 32);

  H->l2cap_count = 0;
  H->raw_acl_frags = 0;
  selftest_replenish_credits(H, 2u); /* Only 2 credits! 69B Public Key (3 frags) + 21B Confirm (1 frag) = 4 frags! */
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_SMP, pka_pdu, sizeof pka_pdu, 27u);
  ST_CHECK(H->raw_acl_frags == 2u && H->d.proto.credits_avail == 0u,
           "Strictly respected credits_avail == 2 during multi-fragment SMP Public Key TX");
  selftest_replenish_credits(H, 2u); /* Return 2 completed credits -> remaining 2 fragments drain! */
  ST_CHECK(H->raw_acl_frags == 4u && H->l2cap_count == 2u,
           "Drained remaining SMP Public Key + Pairing Confirm fragments upon credit return");
  ST_CHECK(H->l2cap_pdus[0][0] == BT_SMP_CMD_PUBLIC_KEY && H->l2cap_lens[0] == 65u, "Received Peripheral PKb");
  ST_CHECK(H->l2cap_pdus[1][0] == BT_SMP_CMD_PAIRING_CONFIRM && H->l2cap_lens[1] == 17u, "Received Peripheral Cb");

  uint8_t pkb_be[64], cb_got_be[16], dh_central_be[32];
  bt_rev_copy(pkb_be,      H->l2cap_pdus[0] + 1,  32);
  bt_rev_copy(pkb_be + 32, H->l2cap_pdus[0] + 33, 32);
  bt_rev_copy(cb_got_be,   H->l2cap_pdus[1] + 1,  16);
  ST_CHECK(bt_p256_dhkey(priv_a_be, pkb_be, dh_central_be), "Central ECDH DHKey");

  /* Switch link to DLE 251 octets (0x3e/0x07 LE Data Length Change) just like real WCN7860 + iPhone 17 Pro */
  const uint8_t ev_dle[] = {
    0x04u, 0x3eu, 0x0bu, 0x07u, 0x40u, 0x00u, 0xfbu, 0x00u, 0x48u, 0x08u, 0xfbu, 0x00u, 0x48u, 0x08u
  };
  bt_proto_on_hci_evt(&H->d.proto, ev_dle, sizeof ev_dle);
  ST_CHECK(H->d.proto.acl_tx_mtu == 251u, "Updated ACL TX MTU to 251 on LE Data Length Change");

  /* Central sends Pairing Random Na */
  uint8_t na_be[16], na_pdu[17];
  bt_random_bytes(na_be, 16);
  na_pdu[0] = BT_SMP_CMD_PAIRING_RANDOM;
  bt_rev_copy(na_pdu + 1, na_be, 16);

  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_SMP, na_pdu, sizeof na_pdu, 251u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_SMP_CMD_PAIRING_RANDOM, "Received Peripheral Nb");

  uint8_t nb_be[16], cb_exp_be[16];
  bt_rev_copy(nb_be, H->l2cap_pdus[0] + 1, 16);
  bt_smp_f4_be(pkb_be, pka_be, nb_be, 0x00u, cb_exp_be);
  ST_CHECK(bt_ct_memeq(cb_got_be, cb_exp_be, 16), "Central verified Peripheral Cb == f4(PKbx, PKax, Nb, 0)");

  /* Central computes f5(DHKey, Na, Nb, A1, A2) and sends DHKey Check Ea */
  uint8_t a1_be7[7], a2_be7[7], mackey_c[16], ltk_c_be[16], ltk_c_le[16], io_a[3], io_b[3], ea_be[16], eb_exp_be[16];
  static const uint8_t kZero16[16] = {0};
  bt_smp_addr_to_be7(a1_be7, 0x01u, iphone_rpa1_le);
  bt_smp_addr_to_be7(a2_be7, 0x01u, H->d.proto.store.local_addr_le);
  bt_smp_f5_be(dh_central_be, na_be, nb_be, a1_be7, a2_be7, mackey_c, ltk_c_be);
  bt_rev_copy(ltk_c_le, ltk_c_be, 16);
  bt_smp_pdu_to_iocap_be3(io_a, preq);
  bt_smp_pdu_to_iocap_be3(io_b, pres_copy);
  bt_smp_f6_be(mackey_c, na_be, nb_be, kZero16, io_a, a1_be7, a2_be7, ea_be);
  bt_smp_f6_be(mackey_c, nb_be, na_be, kZero16, io_b, a2_be7, a1_be7, eb_exp_be);

  uint8_t ea_pdu[17];
  ea_pdu[0] = BT_SMP_CMD_DHKEY_CHECK;
  bt_rev_copy(ea_pdu + 1, ea_be, 16);

  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_SMP, ea_pdu, sizeof ea_pdu, 251u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_SMP_CMD_DHKEY_CHECK, "Received Peripheral Eb");
  uint8_t eb_got_be[16];
  bt_rev_copy(eb_got_be, H->l2cap_pdus[0] + 1, 16);
  ST_CHECK(bt_ct_memeq(eb_got_be, eb_exp_be, 16), "Central verified Peripheral Eb == f6(MacKey, Nb, Na, 0, IOcapB, A2, A1)");

  /* Controller sends 0x3e/0x05 HCI_LE_Long_Term_Key_Request (EDIV=0, Rand=0) */
  H->cmd_log_op_count = 0;
  uint8_t ev_ltk_req[16] = { 0x04u, 0x3eu, 0x0du, 0x05u, 0x40u, 0x00u }; /* Rand[8]=0, EDIV=0 */
  bt_proto_on_hci_evt(&H->d.proto, ev_ltk_req, sizeof ev_ltk_req);
  ST_CHECK(H->cmd_log_op_count == 1u && H->cmd_log_ops[0] == 0x201au && H->last_cmd_plen == 18u,
           "Sent 0x201a HCI_LE_Long_Term_Key_Request_Reply");
  ST_CHECK(bt_ct_memeq(H->last_cmd_params + 2, ltk_c_le, 16), "HCI LTK matches derived LE SC LTK (little-endian)");
  selftest_ack_all_cmds(H, 0x00u);

  /* Controller sends 0x08 HCI_Encryption_Change (Status=0, Enabled=1) */
  H->l2cap_count = 0;
  H->ipc_count = 0;
  selftest_replenish_credits(H, 2u);
  const uint8_t ev_enc_on[] = { 0x04u, 0x59u, 0x05u, 0x00u, 0x40u, 0x00u, 0x01u, 0x10u };
  bt_proto_on_hci_evt(&H->d.proto, ev_enc_on, sizeof ev_enc_on);
  selftest_replenish_credits(H, 2u);
  bt_proto_tick(&H->d.proto, H->d.proto.now_ms + 300u);
  selftest_replenish_credits(H, 2u);
  ST_CHECK(H->d.proto.encrypted, "Link marked encrypted");
  ST_CHECK(H->ipc_count >= 1u && strstr(H->ipc_lines[0], "\"encrypted\":true") != NULL,
           "Emitted ble_state encrypted:true JSON");

  /* Verify Peripheral distributed Phase 3 Identity Info (0x08) + Identity Address (0x09) + started ATT MTU req */
  ST_CHECK(H->l2cap_count == 3u &&
           H->l2cap_cids[0] == BT_L2CAP_CID_SMP && H->l2cap_pdus[0][0] == BT_SMP_CMD_IDENT_INFO &&
           H->l2cap_cids[1] == BT_L2CAP_CID_SMP && H->l2cap_pdus[1][0] == BT_SMP_CMD_IDENT_ADDR_INFO &&
           H->l2cap_cids[2] == BT_L2CAP_CID_ATT && H->l2cap_pdus[2][0] == BT_ATT_OP_MTU_REQ,
           "Distributed Responder IRK/IdentityAddr and kicked off ATT Exchange MTU (247)");

  /* Central sends Phase 3 iPhone IRK (0x08) + Public Identity Address (0x09) */
  uint8_t id_info_pdu[17];
  id_info_pdu[0] = BT_SMP_CMD_IDENT_INFO;
  memcpy(id_info_pdu + 1, iphone_irk_le, 16);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_SMP, id_info_pdu, sizeof id_info_pdu, 251u);

  uint8_t id_addr_pdu[8];
  id_addr_pdu[0] = BT_SMP_CMD_IDENT_ADDR_INFO;
  id_addr_pdu[1] = 0x00u; /* Public */
  memcpy(id_addr_pdu + 2, iphone_id_le, 6);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_SMP, id_addr_pdu, sizeof id_addr_pdu, 251u);
  printf("  [PASS] BLE SMP LE Secure Connections Just-Works handshake, credit flow control & bond persistence\n");

  /* 4. Dual-Role ATT: Complete GATT Client Discovery (ANCS + AMS) + Simultaneous HOGP Server Operations */
  /* Respond to ATT MTU Request (247) */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  const uint8_t att_mtu_rsp[] = { BT_ATT_OP_MTU_RSP, 0xf7u, 0x00u };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, att_mtu_rsp, sizeof att_mtu_rsp, 251u);
  ST_CHECK(H->d.proto.gatt.mtu == 247u, "Negotiated ATT MTU = 247");
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_FIND_BY_TYPE_VAL_REQ &&
           memcmp(H->l2cap_pdus[0] + 7, kUuidAncsSvcLe, 16) == 0, "Sent Find By Type Value for ANCS");

  /* Simultaneously while our Client request is in flight, iPhone queries our HOGP Report Map & subscribes CCCDs! */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, att_read_map, sizeof att_read_map, 251u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_READ_RSP &&
           H->l2cap_lens[0] == 1u + sizeof(kBtHidReportMap),
           "Encrypted 0x2A4B Report Map full read succeeded simultaneously during Client discovery");

  /* Also verify 0x0C Read Blob at offset 22 */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  const uint8_t att_blob_map[] = { BT_ATT_OP_READ_BLOB_REQ, (uint8_t)H_HID_MAP_VAL, 0x00u, 22u, 0x00u };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, att_blob_map, sizeof att_blob_map, 251u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_READ_BLOB_RSP &&
           H->l2cap_lens[0] == 1u + sizeof(kBtHidReportMap) - 22u, "0x0C Read Blob on HID Report Map");

  /* iPhone writes 0x0100 to Keyboard, Mouse, and Consumer CCCDs */
  const uint16_t hid_cccds[3] = { H_HID_KBD_IN_CCCD, H_HID_MOUSE_IN_CCCD, H_HID_CONS_IN_CCCD };
  for (int i = 0; i < 3; i++) {
    H->l2cap_count = 0;
    selftest_replenish_credits(H, 2u);
    uint8_t wreq[5] = { BT_ATT_OP_WRITE_REQ, (uint8_t)hid_cccds[i], 0x00u, 0x01u, 0x00u };
    selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, wreq, sizeof wreq, 251u);
    ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_WRITE_RSP, "HID CCCD Write Response");
  }

  /* Complete ANCS Service discovery: handles 0x0100..0x0108
   *   NS: decl 0x0101, val 0x0102, cccd 0x0103
   *   CP: decl 0x0104, val 0x0105
   *   DS: decl 0x0106, val 0x0107, cccd 0x0108
   */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  const uint8_t ancs_svc_rsp[] = { BT_ATT_OP_FIND_BY_TYPE_VAL_RSP, 0x00u, 0x01u, 0x08u, 0x01u };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ancs_svc_rsp, sizeof ancs_svc_rsp, 251u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_READ_BY_TYPE_REQ, "ANCS Read By Type 0x2803");

  uint8_t ancs_chars_rsp[2 + 21 * 3];
  ancs_chars_rsp[0] = BT_ATT_OP_READ_BY_TYPE_RSP;
  ancs_chars_rsp[1] = 21u;
  bt_put_le16(ancs_chars_rsp + 2,  0x0101u); ancs_chars_rsp[4]  = 0x10u; bt_put_le16(ancs_chars_rsp + 5,  0x0102u);
  memcpy(ancs_chars_rsp + 7,  kUuidAncsNotifSrcLe, 16);
  bt_put_le16(ancs_chars_rsp + 23, 0x0104u); ancs_chars_rsp[25] = 0x08u; bt_put_le16(ancs_chars_rsp + 26, 0x0105u);
  memcpy(ancs_chars_rsp + 28, kUuidAncsCtrlPtLe,   16);
  bt_put_le16(ancs_chars_rsp + 44, 0x0106u); ancs_chars_rsp[46] = 0x10u; bt_put_le16(ancs_chars_rsp + 47, 0x0107u);
  memcpy(ancs_chars_rsp + 49, kUuidAncsDataSrcLe,  16);

  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ancs_chars_rsp, sizeof ancs_chars_rsp, 251u);
  /* Next read_chars from 0x0107..0x0108 gets Attribute Not Found */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  const uint8_t att_not_found[] = { BT_ATT_OP_ERROR_RSP, BT_ATT_OP_READ_BY_TYPE_REQ, 0x07u, 0x01u, BT_ATT_ERR_ATTR_NOT_FOUND };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, att_not_found, sizeof att_not_found, 251u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_FIND_INFO_REQ &&
           bt_get_le16(H->l2cap_pdus[0] + 1) == 0x0108u, "Find Info for Data Source CCCD");

  /* Return DS CCCD = 0x0108 */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  const uint8_t ds_cccd_rsp[] = { BT_ATT_OP_FIND_INFO_RSP, 0x01u, 0x08u, 0x01u, 0x02u, 0x29u };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ds_cccd_rsp, sizeof ds_cccd_rsp, 251u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_FIND_INFO_REQ &&
           bt_get_le16(H->l2cap_pdus[0] + 1) == 0x0103u, "Find Info for Notification Source CCCD");

  /* Return NS CCCD = 0x0103 -> MUST write 0x0100 to Data Source CCCD (0x0108) FIRST! */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  const uint8_t ns_cccd_rsp[] = { BT_ATT_OP_FIND_INFO_RSP, 0x01u, 0x03u, 0x01u, 0x02u, 0x29u };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ns_cccd_rsp, sizeof ns_cccd_rsp, 251u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_WRITE_REQ &&
           bt_get_le16(H->l2cap_pdus[0] + 1) == 0x0108u && bt_get_le16(H->l2cap_pdus[0] + 3) == 0x0001u,
           "Subscribed ANCS Data Source CCCD (0x0108) FIRST");

  /* Write Rsp -> MUST write 0x0100 to Notification Source CCCD (0x0103) SECOND! */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  const uint8_t att_wr_rsp = BT_ATT_OP_WRITE_RSP;
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, &att_wr_rsp, 1u, 251u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_WRITE_REQ &&
           bt_get_le16(H->l2cap_pdus[0] + 1) == 0x0103u && bt_get_le16(H->l2cap_pdus[0] + 3) == 0x0001u,
           "Subscribed ANCS Notification Source CCCD (0x0103) SECOND");

  /* Write Rsp -> advances to AMS Service discovery */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, &att_wr_rsp, 1u, 251u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_FIND_BY_TYPE_VAL_REQ &&
           memcmp(H->l2cap_pdus[0] + 7, kUuidAmsSvcLe, 16) == 0, "Sent Find By Type Value for AMS");

  /* Complete AMS Service discovery: handles 0x0200..0x0207
   *   RC: decl 0x0201, val 0x0202
   *   EU: decl 0x0203, val 0x0204, cccd 0x0205
   *   EA: decl 0x0206, val 0x0207
   */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  const uint8_t ams_svc_rsp[] = { BT_ATT_OP_FIND_BY_TYPE_VAL_RSP, 0x00u, 0x02u, 0x07u, 0x02u };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ams_svc_rsp, sizeof ams_svc_rsp, 251u);

  uint8_t ams_chars_rsp[2 + 21 * 3];
  ams_chars_rsp[0] = BT_ATT_OP_READ_BY_TYPE_RSP;
  ams_chars_rsp[1] = 21u;
  bt_put_le16(ams_chars_rsp + 2,  0x0201u); ams_chars_rsp[4]  = 0x08u; bt_put_le16(ams_chars_rsp + 5,  0x0202u);
  memcpy(ams_chars_rsp + 7,  kUuidAmsRemoteCmdLe,  16);
  bt_put_le16(ams_chars_rsp + 23, 0x0203u); ams_chars_rsp[25] = 0x18u; bt_put_le16(ams_chars_rsp + 26, 0x0204u);
  memcpy(ams_chars_rsp + 28, kUuidAmsEntityUpdLe,  16);
  bt_put_le16(ams_chars_rsp + 44, 0x0206u); ams_chars_rsp[46] = 0x0au; bt_put_le16(ams_chars_rsp + 47, 0x0207u);
  memcpy(ams_chars_rsp + 49, kUuidAmsEntityAttrLe, 16);

  selftest_replenish_credits(H, 2u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ams_chars_rsp, sizeof ams_chars_rsp, 251u);
  const uint8_t ams_not_found[] = { BT_ATT_OP_ERROR_RSP, BT_ATT_OP_READ_BY_TYPE_REQ, 0x07u, 0x02u, BT_ATT_ERR_ATTR_NOT_FOUND };
  selftest_replenish_credits(H, 2u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ams_not_found, sizeof ams_not_found, 251u);

  const uint8_t eu_cccd_rsp[] = { BT_ATT_OP_FIND_INFO_RSP, 0x01u, 0x05u, 0x02u, 0x02u, 0x29u };
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, eu_cccd_rsp, sizeof eu_cccd_rsp, 251u);
  ST_CHECK(H->l2cap_count == 1u && bt_get_le16(H->l2cap_pdus[0] + 1) == 0x0205u, "Enable AMS Entity Update CCCD");

  /* Ack EU CCCD -> Player Entity Update write -> Track Entity Update write -> Ready (L2CAP 7.5ms conn param req!) */
  selftest_replenish_credits(H, 2u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, &att_wr_rsp, 1u, 251u);
  selftest_replenish_credits(H, 2u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, &att_wr_rsp, 1u, 251u);
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, &att_wr_rsp, 1u, 251u);
  ST_CHECK(H->d.proto.gatt.phase == BT_GC_READY, "GATT Client reached BT_GC_READY");
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_cids[0] == BT_L2CAP_CID_SIG && H->l2cap_pdus[0][0] == 0x12u,
           "Requested 7.5ms-15ms L2CAP Connection Parameter Update for 120Hz cursor");
  printf("  [PASS] GATT Client ANCS + AMS discovery (Data Source CCCD before Notification Source CCCD)\n");

  /* 5. Test HOGP JSON Commands: Smooth Mouse (including negative dx/dy & credit=0 coalescing), Keyboard, Consumer */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  daemon_handle_ipc_command(&H->d, "{\"cmd\":\"mouse\",\"dx\":12,\"dy\":-4,\"buttons\":1,\"wheel\":-2}");
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_cids[0] == BT_L2CAP_CID_ATT &&
           H->l2cap_lens[0] == 7u && H->l2cap_pdus[0][0] == BT_ATT_OP_HANDLE_VAL_NTF &&
           bt_get_le16(H->l2cap_pdus[0] + 1) == H_HID_MOUSE_IN_VAL &&
           H->l2cap_pdus[0][3] == 0x01u &&
           (int8_t)H->l2cap_pdus[0][4] == 12 &&
           (int8_t)H->l2cap_pdus[0][5] == -4 &&
           (int8_t)H->l2cap_pdus[0][6] == -2, "HOGP Report ID 2 Universal 8-bit Mouse notification");

  /* Test 120Hz mouse coalescing when credits_avail == 0 */
  H->l2cap_count = 0;
  H->d.proto.credits_avail = 0u;
  daemon_handle_ipc_command(&H->d, "{\"cmd\":\"mouse\",\"dx\":10,\"dy\":-5,\"buttons\":0,\"wheel\":0}");
  daemon_handle_ipc_command(&H->d, "{\"cmd\":\"mouse\",\"dx\":25,\"dy\":-15,\"buttons\":0,\"wheel\":0}");
  ST_CHECK(H->d.proto.acl_q_count == 1u, "Coalesced two credit-starved 120Hz mouse packets into 1 ACL slot");
  selftest_replenish_credits(H, 2u);
  ST_CHECK(H->l2cap_count == 1u &&
           (int8_t)H->l2cap_pdus[0][4] == 35 &&
           (int8_t)H->l2cap_pdus[0][5] == -20, "Coalesced mouse delta exact sum (35, -20)");

  /* Keyboard Report ID 1 */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  daemon_handle_ipc_command(&H->d, "{\"cmd\":\"key\",\"mods\":2,\"keys\":[4,0,0,0,0,0]}");
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_lens[0] == 11u &&
           bt_get_le16(H->l2cap_pdus[0] + 1) == H_HID_KBD_IN_VAL &&
           H->l2cap_pdus[0][3] == 2u && H->l2cap_pdus[0][5] == 4u, "HOGP Report ID 1 Keyboard notification");

  /* Consumer Control Report ID 3 (usage 205 Play/Pause + auto 0 release, plus deduplicated explicit 0) */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  daemon_handle_ipc_command(&H->d, "{\"cmd\":\"consumer\",\"usage\":205}");
  daemon_handle_ipc_command(&H->d, "{\"cmd\":\"consumer\",\"usage\":0}");
  ST_CHECK(H->l2cap_count == 2u &&
           bt_get_le16(H->l2cap_pdus[0] + 3) == 205u &&
           bt_get_le16(H->l2cap_pdus[1] + 3) == 0u, "HOGP Report ID 3 Consumer press + auto-release");
  printf("  [PASS] HOGP HID Server notifications (Mouse 16-bit + 120Hz coalescing, Keyboard, Consumer)\n");

  /* 6. Test ANCS Notification Source + 3-packet Fragmented Data Source Reassembly + PerformNotificationAction */
  H->l2cap_count = 0;
  H->ipc_count = 0;
  selftest_replenish_credits(H, 2u);

  /* EventID=0 (Added), Flags=0x18 (Positive|Negative), CategoryID=1 (IncomingCall), Count=1, UID=42 */
  const uint8_t ancs_ns_call[] = {
    BT_ATT_OP_HANDLE_VAL_NTF, 0x02u, 0x01u,
    0x00u, 0x18u, 0x01u, 0x01u, 42u, 0x00u, 0x00u, 0x00u
  };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ancs_ns_call, sizeof ancs_ns_call, 251u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_WRITE_REQ &&
           bt_get_le16(H->l2cap_pdus[0] + 1) == 0x0105u && H->l2cap_lens[0] == 18u &&
           H->l2cap_pdus[0][3] == 0x00u && bt_get_le32(H->l2cap_pdus[0] + 4) == 42u,
           "Sent GetNotificationAttributes(uid=42) to ANCS Control Point");
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, &att_wr_rsp, 1u, 251u);

  /* Build ANCS Data Source payload and split deliberately across 3 notifications (mid-AttrLen & mid-UTF8 CJK!) */
  const char *s_app = "com.apple.mobilephone";
  const char *s_ttl = "张三";
  const char *s_sub = "中国移动";
  const char *s_msg = "iPhone 17 Pro 来电";
  uint8_t ds_full[256];
  size_t dlen = 0;
  ds_full[dlen++] = 0x00u;
  bt_put_le32(ds_full + dlen, 42u); dlen += 4u;
  const char *attrs[4] = { s_app, s_ttl, s_sub, s_msg };
  for (int i = 0; i < 4; i++) {
    uint16_t al = (uint16_t)strlen(attrs[i]);
    ds_full[dlen++] = (uint8_t)i;
    bt_put_le16(ds_full + dlen, al); dlen += 2u;
    memcpy(ds_full + dlen, attrs[i], al); dlen += al;
  }

  /* Fragment 1: first 7 bytes (cuts right inside Attr 0 length!), Fragment 2: next 26 bytes (cuts mid-CJK!), Fragment 3: rest */
  const size_t cuts[3] = { 7u, 26u, dlen - 33u };
  size_t doff = 0;
  for (int f = 0; f < 3; f++) {
    uint8_t ntf[256];
    ntf[0] = BT_ATT_OP_HANDLE_VAL_NTF;
    bt_put_le16(ntf + 1, 0x0107u);
    memcpy(ntf + 3, ds_full + doff, cuts[f]);
    selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ntf, 3u + cuts[f], 251u);
    doff += cuts[f];
    if (f < 2) ST_CHECK(H->ipc_count == 0u, "Held incomplete fragmented ANCS Data Source stream");
  }
  ST_CHECK(H->ipc_count == 1u &&
           strstr(H->ipc_lines[0], "\"event\":\"ancs\"") != NULL &&
           strstr(H->ipc_lines[0], "\"uid\":42") != NULL &&
           strstr(H->ipc_lines[0], "\"incoming_call\":true") != NULL &&
           strstr(H->ipc_lines[0], "\"positive\":true") != NULL &&
           strstr(H->ipc_lines[0], "\"title\":\"张三\"") != NULL,
           "Reassembled 3-fragment ANCS Data Source notification & emitted clean UTF-8 JSON");

  /* Answer call via IPC {"cmd":"ancs_action","uid":42,"positive":true} */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  daemon_handle_ipc_command(&H->d, "{\"cmd\":\"ancs_action\",\"uid\":42,\"positive\":true}");
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_WRITE_REQ &&
           bt_get_le16(H->l2cap_pdus[0] + 1) == 0x0105u && H->l2cap_lens[0] == 9u &&
           H->l2cap_pdus[0][3] == 0x02u && bt_get_le32(H->l2cap_pdus[0] + 4) == 42u &&
           H->l2cap_pdus[0][8] == 0x00u, "Wrote ANCS PerformNotificationAction(uid=42, ActionIDPositive=0)");
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, &att_wr_rsp, 1u, 251u);

  /* EventID=2 (Removed) -> {"event":"ancs_removed","uid":42} */
  H->ipc_count = 0;
  const uint8_t ancs_ns_rem[] = {
    BT_ATT_OP_HANDLE_VAL_NTF, 0x02u, 0x01u,
    0x02u, 0x00u, 0x01u, 0x00u, 42u, 0x00u, 0x00u, 0x00u
  };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ancs_ns_rem, sizeof ancs_ns_rem, 251u);
  ST_CHECK(H->ipc_count == 1u && strstr(H->ipc_lines[0], "\"event\":\"ancs_removed\"") != NULL &&
           strstr(H->ipc_lines[0], "\"uid\":42") != NULL, "Emitted ancs_removed JSON");
  printf("  [PASS] ANCS fragmented Data Source reassembly, call answer/decline action & removal\n");

  /* 7. Test AMS PlaybackInfo & Remote Command */
  H->ipc_count = 0;
  const uint8_t ams_app[]   = { BT_ATT_OP_HANDLE_VAL_NTF, 0x04u, 0x02u, 0x00u, 0x00u, 0x00u, 'A','p','p','l','e',' ','M','u','s','i','c' };
  const uint8_t ams_art[]   = { BT_ATT_OP_HANDLE_VAL_NTF, 0x04u, 0x02u, 0x02u, 0x00u, 0x00u, 'J','a','y',' ','C','h','o','u' };
  const uint8_t ams_title[] = { BT_ATT_OP_HANDLE_VAL_NTF, 0x04u, 0x02u, 0x02u, 0x02u, 0x00u, 'N','o','c','t','u','r','n','e' };
  const uint8_t ams_play[]  = { BT_ATT_OP_HANDLE_VAL_NTF, 0x04u, 0x02u, 0x00u, 0x01u, 0x00u, '1',',','1','.','0',',','1','2','.','3' };
  const uint8_t ams_pause[] = { BT_ATT_OP_HANDLE_VAL_NTF, 0x04u, 0x02u, 0x00u, 0x01u, 0x00u, '0',',','0','.','0',',','1','5','.','0' };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ams_app,   sizeof ams_app,   251u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ams_art,   sizeof ams_art,   251u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ams_title, sizeof ams_title, 251u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ams_play,  sizeof ams_play,  251u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_ATT, ams_pause, sizeof ams_pause, 251u);
  ST_CHECK(H->ipc_count == 2u &&
           strstr(H->ipc_lines[0], "\"playing\":true") != NULL &&
           strstr(H->ipc_lines[0], "\"title\":\"Nocturne\"") != NULL &&
           strstr(H->ipc_lines[0], "\"artist\":\"Jay Chou\"") != NULL &&
           strstr(H->ipc_lines[0], "\"app\":\"Apple Music\"") != NULL &&
           strstr(H->ipc_lines[1], "\"playing\":false") != NULL,
           "AMS Entity Update & PlaybackInfo JSON events");

  H->l2cap_count = 0;
  selftest_replenish_credits(H, 2u);
  daemon_handle_ipc_command(&H->d, "{\"cmd\":\"ams_cmd\",\"id\":2}");
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_ATT_OP_WRITE_REQ &&
           bt_get_le16(H->l2cap_pdus[0] + 1) == 0x0202u && H->l2cap_lens[0] == 4u &&
           H->l2cap_pdus[0][3] == 0x02u, "Wrote 1-byte RemoteCommandID=2 to AMS Remote Command");
  printf("  [PASS] AMS PlaybackInfo parsing & Remote Command control\n");

  /* 8. Test Reload from Disk + Rotated iOS Resolvable Private Address (RPA) Reconnection LTK Lookup! */
  uint8_t saved_mac[6];
  memcpy(saved_mac, H->d.proto.store.local_addr_le, 6);

  /* Compute a BRAND NEW rotated RPA2 = (prand2 || ah(IRK, prand2)) for the same iPhone IRK! */
  const uint8_t prand2_be[3] = { 0x5a, 0x19, 0xc3 }; /* 0x5a top 2 bits == 0b01 valid RPA */
  uint8_t hash2_be[3];
  bt_smp_ah_be(kIphoneIrkBe, prand2_be, hash2_be);
  const uint8_t iphone_rpa2_le[6] = {
    hash2_be[2], hash2_be[1], hash2_be[0], prand2_be[2], prand2_be[1], prand2_be[0]
  };

  /* Re-initialize fresh daemon loading persisted state file from disk */
  memset(H, 0, sizeof(*H));
  daemon_init(&H->d, tmp_state, true, ERHAI_BT_COPROC_IPC_PORT, 0, true);
  H->d.proto.wire_tx = selftest_wire_tx;
  H->d.test_ipc_hook = selftest_ipc_hook;
  H->d.test_ipc_user = H;
  ST_CHECK(memcmp(H->d.proto.store.local_addr_le, saved_mac, 6) == 0, "Persisted static random MAC across restart");

  st.connected      = 1u;
  st.conn_handle    = 0x0041u;
  st.peer_addr_type = 0x01u;
  memcpy(st.peer_addr, iphone_rpa2_le, 6);
  st.credits_avail  = 2u;
  bt_proto_on_state_msg(&H->d.proto, &st);
  selftest_ack_all_cmds(H, 0x00u);
  ST_CHECK(H->d.proto.gatt.peer_has_bond && H->d.proto.gatt.cccd_hid_mouse == 0x0001u,
           "Resolved rotated iPhone RPA via ah(IRK) & restored persisted HOGP CCCDs");

  H->cmd_log_op_count = 0;
  uint8_t ev_ltk_req2[16] = { 0x04u, 0x3eu, 0x0du, 0x05u, 0x41u, 0x00u };
  bt_proto_on_hci_evt(&H->d.proto, ev_ltk_req2, sizeof ev_ltk_req2);
  ST_CHECK(H->cmd_log_op_count == 1u && H->cmd_log_ops[0] == 0x201au &&
           bt_ct_memeq(H->last_cmd_params + 2, ltk_c_le, 16),
           "Replied 0x201a with persisted SC LTK for rotated iPhone RPA");
  printf("  [PASS] Disk bond persistence & rotated iOS RPA reconnection LTK resolution\n");

  /* 9. Test Full BLE Legacy Just-Works Pairing (SC=0: c1, s1 STK, Phase 3 0x06/0x07 LTK+EDIV+Rand & reconnect) */
  bt_proto_handle_disconnected(&H->d.proto);
  selftest_ack_all_cmds(H, 0x00u);
  const uint8_t leg_peer_le[6] = { 0x31, 0x41, 0x59, 0x26, 0x53, 0x58 };
  st.connected      = 1u;
  st.conn_handle    = 0x0042u;
  st.peer_addr_type = 0x00u;
  memcpy(st.peer_addr, leg_peer_le, 6);
  st.credits_avail  = 4u;
  bt_proto_on_state_msg(&H->d.proto, &st);
  selftest_ack_all_cmds(H, 0x00u);

  H->l2cap_count = 0;
  const uint8_t leg_preq[7] = { 0x01u, 0x03u, 0x00u, 0x01u /* Bonding only, SC=0 */, 0x10u, 0x03u, 0x03u };
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_SMP, leg_preq, sizeof leg_preq, 27u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == 0x02u && H->l2cap_pdus[0][3] == 0x01u,
           "Legacy Pairing Response (SC=0, Bonding=1)");
  uint8_t leg_pres[7];
  memcpy(leg_pres, H->l2cap_pdus[0], 7);

  uint8_t mrand_le[16] = { 0x10,0x21,0x32,0x43,0x54,0x65,0x76,0x87,0x98,0xa9,0xba,0xcb,0xdc,0xed,0xfe,0x0f };
  uint8_t ca_pdu[17];
  ca_pdu[0] = BT_SMP_CMD_PAIRING_CONFIRM;
  bt_smp_c1_le(kZero16, mrand_le, leg_preq, leg_pres, 0x00u, leg_peer_le,
               0x01u, H->d.proto.store.local_addr_le, ca_pdu + 1);

  H->l2cap_count = 0;
  selftest_replenish_credits(H, 4u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_SMP, ca_pdu, sizeof ca_pdu, 27u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_SMP_CMD_PAIRING_CONFIRM, "Legacy Peripheral Confirm Cb");
  uint8_t leg_cb_le[16];
  memcpy(leg_cb_le, H->l2cap_pdus[0] + 1, 16);

  uint8_t mr_pdu[17];
  mr_pdu[0] = BT_SMP_CMD_PAIRING_RANDOM;
  memcpy(mr_pdu + 1, mrand_le, 16);
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 4u);
  selftest_inject_central_l2cap(H, BT_L2CAP_CID_SMP, mr_pdu, sizeof mr_pdu, 27u);
  ST_CHECK(H->l2cap_count == 1u && H->l2cap_pdus[0][0] == BT_SMP_CMD_PAIRING_RANDOM, "Legacy Peripheral Random Srand");

  uint8_t srand_le[16], exp_leg_cb[16], srand_be[16], mrand_be[16], stk_be[16], stk_le[16];
  memcpy(srand_le, H->l2cap_pdus[0] + 1, 16);
  bt_smp_c1_le(kZero16, srand_le, leg_preq, leg_pres, 0x00u, leg_peer_le,
               0x01u, H->d.proto.store.local_addr_le, exp_leg_cb);
  ST_CHECK(bt_ct_memeq(leg_cb_le, exp_leg_cb, 16), "Verified Legacy Peripheral c1 confirm");
  bt_rev_copy(srand_be, srand_le, 16);
  bt_rev_copy(mrand_be, mrand_le, 16);
  bt_smp_s1_be(kZero16, srand_be, mrand_be, stk_be);
  bt_rev_copy(stk_le, stk_be, 16);

  /* Controller requests STK (EDIV=0, Rand=0) */
  H->cmd_log_op_count = 0;
  uint8_t ev_stk_req[16] = { 0x04u, 0x3eu, 0x0du, 0x05u, 0x42u, 0x00u };
  bt_proto_on_hci_evt(&H->d.proto, ev_stk_req, sizeof ev_stk_req);
  ST_CHECK(H->cmd_log_op_count == 1u && H->cmd_log_ops[0] == 0x201au &&
           bt_ct_memeq(H->last_cmd_params + 2, stk_le, 16), "Replied 0x201a with Legacy s1 STK");
  selftest_ack_all_cmds(H, 0x00u);

  /* Encrypt link -> Peripheral distributes 0x06 Encryption Info + 0x07 Master Identification + 0x08/0x09 */
  H->l2cap_count = 0;
  selftest_replenish_credits(H, 6u);
  const uint8_t ev_enc_leg[] = { 0x04u, 0x08u, 0x04u, 0x00u, 0x42u, 0x00u, 0x01u };
  bt_proto_on_hci_evt(&H->d.proto, ev_enc_leg, sizeof ev_enc_leg);
  ST_CHECK(H->l2cap_count >= 2u && H->l2cap_pdus[0][0] == BT_SMP_CMD_ENCRYPT_INFO &&
           H->l2cap_pdus[1][0] == BT_SMP_CMD_MASTER_IDENT, "Distributed Legacy Phase 3 LTK + EDIV/Rand");
  uint8_t dist_ltk[16], dist_rand[8];
  uint16_t dist_ediv = bt_get_le16(H->l2cap_pdus[1] + 1);
  memcpy(dist_ltk,  H->l2cap_pdus[0] + 1, 16);
  memcpy(dist_rand, H->l2cap_pdus[1] + 3, 8);

  /* Verify Legacy Reconnection LTK lookup by non-zero EDIV/Rand, and Negative Reply for unknown EDIV */
  bt_proto_handle_disconnected(&H->d.proto);
  selftest_ack_all_cmds(H, 0x00u);
  bt_proto_on_state_msg(&H->d.proto, &st);
  selftest_ack_all_cmds(H, 0x00u);
  H->cmd_log_op_count = 0;
  uint8_t ev_leg_reconn[16] = { 0x04u, 0x3eu, 0x0du, 0x05u, 0x42u, 0x00u };
  memcpy(ev_leg_reconn + 6, dist_rand, 8);
  bt_put_le16(ev_leg_reconn + 14, dist_ediv);
  bt_proto_on_hci_evt(&H->d.proto, ev_leg_reconn, sizeof ev_leg_reconn);
  ST_CHECK(H->cmd_log_op_count == 1u && H->cmd_log_ops[0] == 0x201au &&
           bt_ct_memeq(H->last_cmd_params + 2, dist_ltk, 16), "Legacy reconnection LTK lookup by EDIV/Rand");
  selftest_ack_all_cmds(H, 0x00u);

  H->cmd_log_op_count = 0;
  bt_put_le16(ev_leg_reconn + 14, (uint16_t)(dist_ediv ^ 0xffffu));
  bt_proto_on_hci_evt(&H->d.proto, ev_leg_reconn, sizeof ev_leg_reconn);
  ST_CHECK(H->cmd_log_op_count == 1u && H->cmd_log_ops[0] == 0x201bu,
           "Unknown EDIV cleanly returns 0x201b Negative Reply");
  printf("  [PASS] BLE Legacy Just-Works (c1, s1 STK, Phase 3 LTK/EDIV/Rand & Negative Reply)\n");

  /* 10. Test Live Loopback TCP IPC Server (127.0.0.1 multi-client immediate ble_state push) */
  int lfd = open_ipc_server(0u);
  ST_CHECK(lfd >= 0, "Bound live 127.0.0.1 loopback IPC socket");
  struct sockaddr_in bound_sin;
  socklen_t bslen = sizeof bound_sin;
  ST_CHECK(getsockname(lfd, (struct sockaddr *)&bound_sin, &bslen) == 0, "getsockname on IPC server");
  H->d.ipc_listen_fd = lfd;

  int c1 = socket(AF_INET, SOCK_STREAM, 0);
  int c2 = socket(AF_INET, SOCK_STREAM, 0);
  ST_CHECK(c1 >= 0 && c2 >= 0, "Created 2 local IPC client sockets");
  ST_CHECK(connect(c1, (struct sockaddr *)&bound_sin, sizeof bound_sin) == 0 &&
           connect(c2, (struct sockaddr *)&bound_sin, sizeof bound_sin) == 0, "Connected 2 simultaneous IPC clients");
  (void)set_nonblock_cloexec(c1);
  (void)set_nonblock_cloexec(c2);

  struct pollfd pf1 = { .fd = c1, .events = POLLIN, .revents = 0 };
  struct pollfd pf2 = { .fd = c2, .events = POLLIN, .revents = 0 };
  for (int spin = 0; spin < 20; spin++) {
    daemon_accept_ipc(&H->d);
    if (poll(&pf1, 1, 10) > 0 && poll(&pf2, 1, 10) > 0) break;
  }
  char rbuf1[512] = {0}, rbuf2[512] = {0};
  ssize_t rn1 = recv(c1, rbuf1, sizeof(rbuf1) - 1u, 0);
  ssize_t rn2 = recv(c2, rbuf2, sizeof(rbuf2) - 1u, 0);
  close(c1);
  close(c2);
  for (size_t i = 0; i < BT_MAX_IPC_CLIENTS; i++) ipc_client_close(&H->d.clients[i]);
  close(lfd);
  H->d.ipc_listen_fd = -1;
  ST_CHECK(rn1 > 0 && rn2 > 0 &&
           strstr(rbuf1, "\"event\":\"ble_state\"") != NULL &&
           strstr(rbuf2, "\"event\":\"ble_state\"") != NULL,
           "Both IPC clients immediately received initial ble_state JSON line");
  printf("  [PASS] Live 127.0.0.1 multi-client non-blocking TCP JSON-Lines IPC server\n");

  unlink(tmp_state);
  free(H);
  printf("erhai-bt-coproc self-test: ALL TESTS PASSED (100%%)\n");
  return 0;
}

/* ========================================================================= CLI Entrypoint */
static void usage(FILE *f)
{
  fprintf(f, "usage: erhai-bt-coproc [--state-file FILE] [--ipc-port PORT] [--mock-tcp PORT] [--no-h4-prefix]\n"
             "       erhai-bt-coproc --self-test\n");
}

int main(int argc, char **argv)
{
  const char *state_file = BT_DEFAULT_STATE_FILE;
  uint16_t ipc_port      = ERHAI_BT_COPROC_IPC_PORT;
  uint16_t mock_tcp_port = 0u;
  bool use_h4_prefix     = true;
  bool self_test         = false;

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--self-test") == 0) {
      self_test = true;
    } else if (strcmp(argv[i], "--state-file") == 0 && i + 1 < argc) {
      state_file = argv[++i];
    } else if (strcmp(argv[i], "--ipc-port") == 0 && i + 1 < argc) {
      long p = strtol(argv[++i], NULL, 10);
      if (p <= 0 || p > 65535) { usage(stderr); return 64; }
      ipc_port = (uint16_t)p;
    } else if (strcmp(argv[i], "--mock-tcp") == 0 && i + 1 < argc) {
      long p = strtol(argv[++i], NULL, 10);
      if (p <= 0 || p > 65535) { usage(stderr); return 64; }
      mock_tcp_port = (uint16_t)p;
    } else if (strcmp(argv[i], "--no-h4-prefix") == 0) {
      use_h4_prefix = false;
    } else if (strcmp(argv[i], "--trace") == 0) {
      gTraceEnabled = true;
    } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
      usage(stdout);
      return 0;
    } else {
      usage(stderr);
      return 64;
    }
  }

  if (self_test) return run_self_test();

#ifdef __APPLE__
  if (mock_tcp_port == 0u && geteuid() != 0) {
    fprintf(stderr, "erhai-bt-coproc: run as root (or pass --mock-tcp PORT for local testing)\n");
    return 1;
  }
#else
  if (mock_tcp_port == 0u) {
    fprintf(stderr, "erhai-bt-coproc: macOS kern_ctl unavailable on Linux; pass --self-test or --mock-tcp PORT\n");
    return 64;
  }
#endif

  signal(SIGPIPE, SIG_IGN);
  signal(SIGINT,  on_signal);
  signal(SIGTERM, on_signal);

  if (mock_tcp_port == 0u) {
    openlog("erhai-bt-coproc", LOG_PID, LOG_DAEMON);
    gUseSyslog = true;
  }

  struct daemon_ctx *d = (struct daemon_ctx *)calloc(1, sizeof(*d));
  if (!d) return 1;
  daemon_init(d, state_file, true, ipc_port, mock_tcp_port, use_h4_prefix);
  int rc = run_daemon(d);
  free(d);
  return rc;
}
