#pragma once
namespace wireless {
struct Copy {
  const char *title, *check, *found, *action, *current, *charge, *busy, *error,
             *retry, *installing, *power, *recovered, *kept, *restarting, *updated, *close,
             *offline, *network, *wifi, *chargeHint, *errorHint;
};
constexpr Copy copy[] = {
  {"アップデート","確認中…","新しいバージョンがあります","今すぐ更新","最新です","電池残量が不足しています","使用中です","更新できませんでした","再試行","更新中","電源を切らないでください","前のバージョンに戻しました","設定はそのままです","再起動中","更新しました","閉じる","Wi-Fi未接続","更新にはWi-Fiが必要です","Wi-Fi設定","充電してからお試しください","Wi-Fiを確認してください"},
  {"Update","Checking…","New version available","Update now","Up to date","Low battery","Watch in use","Update failed","Try again","Updating","Keep the watch on","Previous version restored","Settings kept","Restarting","Updated","Close","Wi-Fi disconnected","Wi-Fi is required to update","Wi-Fi settings","Charge the watch and try again","Check Wi-Fi"},
  {"업데이트","확인 중…","새 버전이 있습니다","지금 업데이트","최신 버전입니다","배터리 부족","사용 중입니다","업데이트 실패","다시 시도","업데이트 중","전원을 끄지 마세요","이전 버전으로 복구했습니다","설정은 유지됩니다","재시작 중","업데이트 완료","닫기","Wi-Fi 연결 안 됨","업데이트하려면 Wi-Fi가 필요합니다","Wi-Fi 설정","충전 후 다시 시도하세요","Wi-Fi를 확인하세요"},
  {"更新","檢查中…","有新版本","立即更新","已是最新版本","電量不足","使用中","更新失敗","重試","正在更新","請勿關機","已回復上一版本","已保留設定","正在重新啟動","已更新","關閉","未連接 Wi-Fi","更新需要連接 Wi-Fi","Wi-Fi 設定","請充電後再試","請檢查 Wi-Fi"},
  {"更新","正在检查…","有新版本","立即更新","已是最新版本","电量不足","使用中","更新失败","重试","正在更新","请勿关机","已恢复上一版本","已保留设置","正在重启","已更新","关闭","未连接 Wi-Fi","更新需要连接 Wi-Fi","Wi-Fi 设置","请充电后重试","请检查 Wi-Fi"},
  {"Mise à jour","Vérification…","Nouvelle version","Mettre à jour","À jour","Batterie faible","Montre occupée","Échec de la mise à jour","Réessayer","Mise à jour","Gardez la montre allumée","Version précédente rétablie","Réglages conservés","Redémarrage","Mise à jour terminée","Fermer","Wi-Fi déconnecté","Le Wi-Fi est nécessaire","Réglages Wi-Fi","Rechargez la montre et réessayez","Vérifiez le Wi-Fi"},
  {"Update","Prüfen…","Neue Version verfügbar","Jetzt aktualisieren","Aktuell","Akku fast leer","Uhr in Gebrauch","Update fehlgeschlagen","Erneut versuchen","Aktualisierung","Uhr eingeschaltet lassen","Alte Version wiederhergestellt","Einstellungen erhalten","Neustart","Aktualisiert","Schließen","Kein WLAN","WLAN für das Update erforderlich","WLAN-Einstellungen","Aufladen und erneut versuchen","WLAN prüfen"},
  {"Aggiornamento","Controllo…","Nuova versione","Aggiorna ora","Versione aggiornata","Batteria scarica","Orologio in uso","Aggiornamento fallito","Riprova","Aggiornamento","Non spegnere l’orologio","Versione precedente ripristinata","Impostazioni mantenute","Riavvio","Aggiornamento riuscito","Chiudi","Wi-Fi disconnesso","Per aggiornare serve il Wi-Fi","Impostazioni Wi-Fi","Ricarica e riprova","Controlla il Wi-Fi"},
  {"Actualización","Buscando…","Nueva versión disponible","Actualizar ahora","Al día","Batería baja","Reloj en uso","No se pudo actualizar","Reintentar","Actualizando","No apagues el reloj","Versión anterior restaurada","Ajustes conservados","Reiniciando","Actualización completada","Cerrar","Sin conexión Wi-Fi","Se necesita Wi-Fi para actualizar","Ajustes de Wi-Fi","Carga el reloj y vuelve a intentarlo","Revisa el Wi-Fi"},
};
}
