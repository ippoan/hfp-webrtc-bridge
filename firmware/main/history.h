// 携帯の通話履歴 (着信と不在着信) を Bluetooth の PBAP で読む。電話帳は読まない。
#pragma once

#include "esp_bt_defs.h"
#include "esp_err.h"
#include "hfp.h"

esp_err_t history_init(hfp_event_cb_t on_event);

// 読み始める。結果は EV_HISTORY を件数分、最後に EV_HISTORY_END。peer が NULL なら「今は読めない」とだけ返す。
void history_request(const uint8_t *peer);
