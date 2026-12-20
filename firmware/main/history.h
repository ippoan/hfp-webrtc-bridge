// 携帯の通話履歴 (着信と不在着信) を Bluetooth の PBAP で読む。電話帳は読まない。
#pragma once

#include "esp_bt_defs.h"
#include "esp_err.h"
#include "hfp.h"

esp_err_t history_init(hfp_event_cb_t on_event);

// list の携帯を順に読む。1 台ごとに EV_HISTORY を件数分と EV_HISTORY_END。count が 0 なら「今は読めない」とだけ返す。
bool history_busy(void);
void history_request(const esp_bd_addr_t *list, int count);
