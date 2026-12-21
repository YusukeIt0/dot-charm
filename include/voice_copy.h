#pragma once
#include "voice.h"
namespace voice {
struct Copy {
  const char *input, *record, *release;
  const char *state[Preparing + 1];
};
constexpr Copy copy[] = {
  {"音声入力","聞いています","離して送信",{"","送信中…","返事を待っています…","Wi-Fiを確認してください","もう一度話してください","MacでDotに接続してください","保存できませんでした","マイクを確認してください","30秒以内で話してください","準備中…"}},
  {"Voice","Listening","Release to send",{"","Sending…","Waiting for Dot…","Check Wi-Fi","Please speak again","Connect to Dot on your Mac","Could not save","Check the microphone","Speak for under 30 seconds","Preparing…"}},
  {"음성 입력","듣고 있어요","놓으면 전송",{"","전송 중…","답변을 기다리는 중…","Wi-Fi를 확인하세요","다시 말해 주세요","Mac에서 Dot에 연결하세요","저장하지 못했습니다","마이크를 확인하세요","30초 이내로 말해 주세요","준비 중…"}},
  {"語音輸入","正在聆聽","放開送出",{"","傳送中…","等待回覆…","請檢查 Wi-Fi","請再說一次","請在 Mac 上連接 Dot","無法儲存","請檢查麥克風","請在 30 秒內說完","準備中…"}},
  {"语音输入","正在聆听","松开发送",{"","发送中…","等待回复…","请检查 Wi-Fi","请再说一次","请在 Mac 上连接 Dot","无法保存","请检查麦克风","请在 30 秒内说完","准备中…"}},
  {"Voix","Écoute…","Relâchez pour envoyer",{"","Envoi…","En attente de Dot…","Vérifiez le Wi-Fi","Répétez, s’il vous plaît","Connectez Dot sur le Mac","Enregistrement impossible","Vérifiez le micro","Parlez moins de 30 secondes","Préparation…"}},
  {"Sprache","Höre zu","Loslassen zum Senden",{"","Senden…","Warte auf Dot…","WLAN prüfen","Bitte erneut sprechen","Dot am Mac verbinden","Speichern fehlgeschlagen","Mikrofon prüfen","Unter 30 Sekunden sprechen","Vorbereitung…"}},
  {"Voce","In ascolto","Rilascia per inviare",{"","Invio…","Attendo Dot…","Verifica il Wi-Fi","Ripeti, per favore","Connetti Dot sul Mac","Salvataggio non riuscito","Verifica il microfono","Parla per meno di 30 secondi","Preparazione…"}},
  {"Voz","Escuchando","Suelta para enviar",{"","Enviando…","Esperando a Dot…","Comprueba el Wi-Fi","Vuelve a hablar","Conecta Dot en el Mac","No se pudo guardar","Comprueba el micrófono","Habla menos de 30 segundos","Preparando…"}}
};
}  // namespace voice
