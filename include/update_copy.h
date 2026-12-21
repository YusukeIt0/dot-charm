#pragma once
namespace wireless {
struct Copy {
  const char *title, *check, *found, *action, *current, *charge, *busy, *error,
             *retry, *installing, *power, *recovered, *kept;
};
constexpr Copy copy[] = {
  {"アップデート","確認中…","新しいバージョンがあります","今すぐ更新","最新のバージョンです","充電してください","使用中です","更新できませんでした","再試行","アップデート中","電源を切らないでください","前のバージョンに戻しました","設定はそのままです"},
  {"Update","Checking…","New version available","Update now","Up to date","Charge the watch","Watch in use","Update failed","Try again","Updating…","Keep the watch on","Previous version restored","Settings kept"},
  {"업데이트","확인 중…","새 버전이 있습니다","지금 업데이트","최신 버전입니다","충전해 주세요","사용 중입니다","업데이트 실패","다시 시도","업데이트 중","전원을 끄지 마세요","이전 버전으로 복구했습니다","설정은 유지됩니다"},
  {"更新","檢查中…","有新版本","立即更新","已是最新版本","請充電","使用中","更新失敗","重試","更新中","請勿關機","已回復上一版本","已保留設定"},
  {"更新","正在检查…","有新版本","立即更新","已是最新版本","请充电","使用中","更新失败","重试","正在更新","请勿关机","已恢复上一版本","已保留设置"},
  {"Mise à jour","Vérification…","Nouvelle version","Mettre à jour","À jour","Rechargez la montre","Montre occupée","Échec de la mise à jour","Réessayer","Mise à jour…","Gardez la montre allumée","Version précédente rétablie","Réglages conservés"},
  {"Update","Prüfen…","Neue Version verfügbar","Jetzt aktualisieren","Aktuell","Uhr aufladen","Uhr in Gebrauch","Update fehlgeschlagen","Erneut versuchen","Aktualisierung…","Uhr eingeschaltet lassen","Alte Version wiederhergestellt","Einstellungen erhalten"},
  {"Aggiornamento","Controllo…","Nuova versione","Aggiorna ora","Versione aggiornata","Carica l’orologio","Orologio in uso","Aggiornamento fallito","Riprova","Aggiornamento…","Non spegnere l’orologio","Versione precedente ripristinata","Impostazioni mantenute"},
  {"Actualización","Buscando…","Nueva versión disponible","Actualizar ahora","Al día","Carga el reloj","Reloj en uso","No se pudo actualizar","Reintentar","Actualizando…","No apagues el reloj","Versión anterior restaurada","Ajustes conservados"}
};
}
