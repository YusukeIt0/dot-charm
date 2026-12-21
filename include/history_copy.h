#pragma once

namespace charm {
struct HistoryCopy {const char *title, *empty, *error;};
constexpr HistoryCopy historyCopy[] = {
  {"会話履歴", "履歴はありません", "履歴を開けません"},
  {"History", "No messages", "History unavailable"},
  {"대화 기록", "기록이 없어요", "기록을 열 수 없어요"},
  {"對話紀錄", "沒有紀錄", "無法開啟紀錄"},
  {"对话记录", "暂无记录", "无法打开记录"},
  {"Historique", "Aucun message", "Historique indisponible"},
  {"Verlauf", "Keine Nachrichten", "Verlauf nicht verfügbar"},
  {"Cronologia", "Nessun messaggio", "Cronologia non disponibile"},
  {"Historial", "Sin mensajes", "Historial no disponible"},
};
}  // namespace charm
