// PC から USB シリアルでファームを更新する (docs/PROTOCOL.md「ファームの更新」)。
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// 更新の直後なら、10 分以内に確定されないとき元の版へ戻す見張りを始める。
void ota_init(void);

// 自分あての命令なら true。can_start が false のあいだは更新を始めない。
bool ota_command(uint8_t cmd, const uint8_t *arg, size_t len, bool can_start);
void ota_data(const uint8_t *payload, size_t len);
