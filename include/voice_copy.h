#pragma once
#include "voice.h"
namespace voice {
struct Copy {
  const char *input, *record, *release;
  const char *state[Unpaired + 1];
};
constexpr Copy copy[] = {
  {"音声入力","聞いています","離して送信",{"","送信中…","","Wi-Fiを確認してください","もう一度話してください","送信できませんでした","保存できませんでした","マイクを確認してください","30秒以内で話してください","準備中…","MacでDotに接続してください"}},
  {"Voice","Listening","Release to send",{"","Sending…","","Check Wi-Fi","Please speak again","Could not send","Could not save","Check the microphone","Speak for under 30 seconds","Preparing…","Connect to Dot on your Mac"}},
  {"음성 입력","듣고 있어요","놓으면 전송",{"","전송 중…","","Wi-Fi를 확인하세요","다시 말해 주세요","전송하지 못했습니다","저장하지 못했습니다","마이크를 확인하세요","30초 이내로 말해 주세요","준비 중…","Mac에서 Dot에 연결하세요"}},
  {"語音輸入","正在聆聽","放開送出",{"","傳送中…","","請檢查 Wi-Fi","請再說一次","無法傳送","無法儲存","請檢查麥克風","請在 30 秒內說完","準備中…","請在 Mac 上連接 Dot"}},
  {"语音输入","正在聆听","松开发送",{"","发送中…","","请检查 Wi-Fi","请再说一次","发送失败","无法保存","请检查麦克风","请在 30 秒内说完","准备中…","请在 Mac 上连接 Dot"}},
  {"Voix","Écoute…","Relâchez pour envoyer",{"","Envoi…","","Vérifiez le Wi-Fi","Répétez, s’il vous plaît","Échec de l’envoi","Enregistrement impossible","Vérifiez le micro","Parlez moins de 30 secondes","Préparation…","Connectez Dot sur le Mac"}},
  {"Sprache","Höre zu","Loslassen zum Senden",{"","Senden…","","WLAN prüfen","Bitte erneut sprechen","Senden fehlgeschlagen","Speichern fehlgeschlagen","Mikrofon prüfen","Unter 30 Sekunden sprechen","Vorbereitung…","Dot am Mac verbinden"}},
  {"Voce","In ascolto","Rilascia per inviare",{"","Invio…","","Verifica il Wi-Fi","Ripeti, per favore","Invio non riuscito","Salvataggio non riuscito","Verifica il microfono","Parla per meno di 30 secondi","Preparazione…","Connetti Dot sul Mac"}},
  {"Voz","Escuchando","Suelta para enviar",{"","Enviando…","","Comprueba el Wi-Fi","Vuelve a hablar","No se pudo enviar","No se pudo guardar","Comprueba el micrófono","Habla menos de 30 segundos","Preparando…","Conecta Dot en el Mac"}}
};
}  // namespace voice
