#pragma once

namespace charm {
// Locale order matches tools/prepare.py. Only built-in examples are translated.
struct Exchange { const char *question, *answer; };
struct HistoryCopy {
  const char *title, *clear, *confirm, *empty, *error;
  Exchange examples[10];
};

constexpr HistoryCopy historyCopy[] = {
  {"会話履歴", "履歴を消去", "端末の履歴を消去？", "履歴はありません", "履歴を開けません", {
    {"明日はどこに行こう？", "海沿いの町を散歩するのはどう？"},
    {"いいね。何時に出よう？", "朝の市場を見るなら、8時の電車がよさそう。"},
    {"持ち物は？", "水と帽子、それから歩きやすい靴があるといいよ。"},
    {"市場の次は？", "川沿いを歩いて、橋を渡ると小さな公園があるよ。"},
    {"そこで休憩しよう。", "ベンチから港が見えるよ。"},
    {"お昼は何にしよう？", "港の近くで魚料理はどう？"},
    {"午後は少し静かな所がいいな。", "丘の上の図書館なら、海を眺めながら本を読めるよ。"},
    {"夕日も見たい。", "帰りに西側の遊歩道に寄ろう。"},
    {"予定をまとめて。", "朝は市場、昼は港、午後は図書館。夕方は海辺を歩こう。"},
    {"どこで会う？", "駅の東口だよ。"},
  }},
  {"History", "Clear history", "Clear this watch’s history?", "No messages", "History unavailable", {
    {"Any ideas for tomorrow?", "How about a walk by the sea?"},
    {"When should we leave?", "Take the 8 o’clock train to catch the morning market."},
    {"What should I bring?", "Water, a hat and comfortable shoes."},
    {"After the market?", "Follow the river across the bridge to a little park."},
    {"Let’s stop there.", "You can see the harbor from the benches."},
    {"Lunch?", "How about fresh fish by the harbor?"},
    {"Somewhere quiet later?", "The library on the hill has a reading room overlooking the sea."},
    {"And sunset?", "Try the western promenade on the way back."},
    {"Remind me of the plan.", "Market, harbor, library, then a sunset walk."},
    {"Where to meet?", "The east exit."},
  }},
  {"대화 기록", "기록 삭제", "기기의 기록을 지울까요?", "기록이 없어요", "기록을 열 수 없어요", {
    {"내일 어디 갈까?", "바닷가를 걸어 보는 건 어때요?"},
    {"몇 시에 출발할까?", "아침 시장을 보려면 8시 기차가 좋아요."},
    {"뭘 챙겨야 해?", "물과 모자, 편한 신발이요."},
    {"시장 다음은?", "강을 따라 걷다가 다리를 건너면 작은 공원이 있어요."},
    {"거기서 쉬자.", "벤치에서 항구가 보여요."},
    {"점심은?", "항구에서 생선구이는 어때요?"},
    {"오후엔 조용한 곳이 좋아.", "언덕 위 도서관에서 바다를 보며 책을 읽을 수 있어요."},
    {"노을도 보고 싶어.", "돌아오는 길에 서쪽 산책로에 들러요."},
    {"일정을 정리해 줘.", "시장, 항구, 도서관 순서로 가고 저녁엔 바다를 걸어요."},
    {"어디서 만나?", "역 동쪽 출구예요."},
  }},
  {"對話紀錄", "清除紀錄", "清除裝置上的紀錄？", "沒有紀錄", "無法開啟紀錄", {
    {"明天去哪裡？", "去海邊走走好嗎？"}, {"幾點出發？", "搭八點的火車就能趕上早市。"},
    {"要帶什麼？", "水、帽子，還有一雙好走的鞋。"}, {"逛完市場呢？", "沿著河走，過橋後有座小公園。"},
    {"去那裡休息吧。", "在長椅上可以看見港口。"}, {"午餐吃什麼？", "去港口吃烤魚吧。"},
    {"下午想找個安靜的地方。", "山丘上的圖書館可以一邊看書一邊看海。"},
    {"還想看夕陽。", "回程可以去西邊的步道。"}, {"幫我整理行程。", "早市、港口、圖書館，傍晚到海邊散步。"},
    {"在哪裡碰面？", "車站東出口。"},
  }},
  {"对话记录", "清除记录", "清除设备上的记录？", "暂无记录", "无法打开记录", {
    {"明天去哪儿？", "去海边走走怎么样？"}, {"几点出发？", "坐八点的火车就能赶上早市。"},
    {"要带什么？", "水、帽子，还有一双舒适的鞋。"}, {"逛完市场呢？", "沿着河走，过桥后有个小公园。"},
    {"在那里休息吧。", "坐在长椅上能看见港口。"}, {"午饭吃什么？", "去港口吃烤鱼吧。"},
    {"下午想找个安静的地方。", "山上的图书馆可以一边看书一边看海。"},
    {"还想看日落。", "回程可以去西边的步道。"}, {"帮我整理一下行程。", "早市、港口、图书馆，傍晚去海边散步。"},
    {"在哪儿见？", "车站东出口。"},
  }},
  {"Historique", "Effacer l’historique", "Effacer sur la montre ?", "Aucun message", "Historique indisponible", {
    {"On fait quoi demain ?", "Une balade en bord de mer ?"}, {"On part quand ?", "Le train de 8 h pour le marché du matin."},
    {"Je prends quoi ?", "De l’eau, un chapeau et de bonnes chaussures."},
    {"Et après le marché ?", "Longe la rivière et traverse le pont pour rejoindre le parc."},
    {"Faisons une pause là.", "Des bancs, on voit le port."}, {"Pour le déjeuner ?", "Du poisson sur le port ?"},
    {"Un endroit calme ensuite ?", "La bibliothèque sur la colline donne sur la mer."},
    {"Et le coucher du soleil ?", "Passe par la promenade à l’ouest."},
    {"Tu me résumes ?", "Marché, port, bibliothèque et balade au crépuscule."}, {"On se retrouve où ?", "À la sortie est."},
  }},
  {"Verlauf", "Verlauf löschen", "Auf der Uhr löschen?", "Keine Nachrichten", "Verlauf nicht verfügbar", {
    {"Was machen wir morgen?", "Wie wäre es mit einem Tag am Meer?"}, {"Wann fahren wir los?", "Mit dem Zug um 8 Uhr zum Markt."},
    {"Was brauche ich?", "Wasser, einen Hut und bequeme Schuhe."},
    {"Und nach dem Markt?", "Am Fluss entlang und über die Brücke zum Park."},
    {"Dort machen wir Pause.", "Von den Bänken aus sieht man den Hafen."}, {"Was gibt’s mittags?", "Frischen Fisch am Hafen?"},
    {"Danach etwas Ruhe?", "Die Bibliothek auf dem Hügel hat Meerblick."},
    {"Und der Sonnenuntergang?", "Auf dem Rückweg an der Westpromenade."},
    {"Noch mal der Plan?", "Markt, Hafen, Bibliothek und ein Abendspaziergang."}, {"Wo treffen wir uns?", "Am Ostausgang."},
  }},
  {"Cronologia", "Cancella cronologia", "Cancellare dall’orologio?", "Nessun messaggio", "Cronologia non disponibile", {
    {"Che facciamo domani?", "Una passeggiata al mare?"}, {"Quando partiamo?", "Col treno delle otto per il mercato."},
    {"Cosa porto?", "Acqua, cappello e scarpe comode."}, {"E dopo il mercato?", "Segui il fiume e attraversa il ponte fino al parco."},
    {"Fermiamoci lì.", "Dalle panchine si vede il porto."}, {"Per pranzo?", "Pesce fresco al porto?"},
    {"Un posto tranquillo?", "Dalla biblioteca in collina puoi vedere il mare."},
    {"E il tramonto?", "Al ritorno passa sul lungomare a ovest."},
    {"Mi ricordi il programma?", "Mercato, porto, biblioteca e passeggiata al tramonto."}, {"Dove ci vediamo?", "All’uscita est."},
  }},
  {"Historial", "Borrar historial", "¿Borrar de este reloj?", "Sin mensajes", "Historial no disponible", {
    {"¿Qué hacemos mañana?", "¿Un paseo junto al mar?"}, {"¿A qué hora salimos?", "En el tren de las ocho para llegar al mercado."},
    {"¿Qué llevo?", "Agua, gorra y calzado cómodo."}, {"¿Y después del mercado?", "Sigue el río y cruza el puente hasta el parque."},
    {"Descansemos allí.", "Desde los bancos se ve el puerto."}, {"¿Y para comer?", "¿Pescado fresco en el puerto?"},
    {"¿Algún sitio tranquilo?", "La biblioteca de la colina tiene vistas al mar."},
    {"¿Y el atardecer?", "A la vuelta, pasa por el paseo del oeste."},
    {"¿Me resumes el plan?", "Mercado, puerto, biblioteca y paseo al atardecer."}, {"¿Dónde quedamos?", "En la salida este."},
  }},
};
}  // namespace charm
