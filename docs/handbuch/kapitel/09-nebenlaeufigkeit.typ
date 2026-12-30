#import "../../vorlage.typ": *

= Nebenläufigkeit <kap-nebenlaeufigkeit>

Im Audiopfad gibt es keinen einzigen Lock. Dieses Kapitel erklärt, warum, was an seine Stelle tritt und wie sich die Threads geordnet beenden.

== Warum kein Lock

Nimmt der Audiothread einen Lock, den gerade ein anderer Thread hält, muss er warten, bis dieser fertig ist. Hat der andere niedrigere Priorität und wird vom Betriebssystem gerade nicht ausgeführt, dauert das beliebig lange. Fünf Millisekunden sind schnell vorbei, und es knackt. Dasselbe gilt für `new`, für Ausgaben auf das Terminal und für jede andere Funktion, die intern einen Lock nimmt.

Die Regel lautet deshalb: *Der Audiothread ruft nichts auf, was auf etwas anderes warten könnte.* Sender und Empfänger halten sich daran, indem alles Nötige vorher angelegt wird.

== Wer mit wem redet

#figure(
  table(
    columns: (1fr, auto, 1fr),
    table.header[von → nach][womit][was],
    [Sender: Audio → Senden], [`PacketRing`, Semaphor], [fertige Pakete],
    [Empfänger: Empfang → Audio], [`FrameRing`], [Frames],
    [Empfänger: Empfang → Audio], [`SpscRing<NetReport>`], [Punkte der Zeitachse],
    [Empfänger: Uhren → Audio, Empfang, Haupt], [Seqlock], [Uhrenabbildung],
    [Empfänger: Uhren → Haupt], [einzelne Atomics], [Zustand und Kennzahlen des Abgleichs],
    [Empfänger: Audio → Haupt], [einzelne Atomics], [Zähler, Zustand],
    [Empfänger: Audio → Haupt], [`SpscRing<PlayoutRecord>`], [Zeilen für `--log`],
    [Empfänger: Haupt → Audio], [ein Atomic], [Lautstärke],
    [Empfänger: Empfang ↔ Haupt], [`asio::post`], [Schnappschuss der Zähler],
  ),
  caption: [Die Übergaben zwischen Threads im laufenden Betrieb.],
) <tab-uebergaben>

== Ringe mit einem Schreiber und einem Leser <kap-nebenlaeufigkeit-ringe>

#auszug("include/spsc_ring.h", "    bool push(const T& value) noexcept {", bis: "        read_.store(r + 1", markiert: ("memory_order_release", "memory_order_acquire"))

Drei Dinge machen das richtig:

- *Jeder Zähler hat einen Besitzer.* Nur der Schreiber ändert `write_`, nur der Leser `read_`. Darum genügt für den eigenen Zähler `relaxed`.
- *Release und Acquire bilden ein Paar.* Erst werden die Daten geschrieben, dann der Zähler mit `release`. Wer den Zähler mit `acquire` liest und den neuen Wert sieht, sieht auch die Daten.
- *Eigene Cache-Zeilen.* Beide Zähler liegen 128 Bytes auseinander. Lägen sie in derselben Zeile, würden die Prozessorkerne sie sich ständig gegenseitig wegnehmen, obwohl jeder nur seinen eigenen ändert.

`FrameRing` arbeitet nach demselben Prinzip mit Frames statt Elementen und bietet zwei Dinge mehr. `acquireRead` gibt den Speicher direkt heraus, in bis zu zwei Stücken, wenn der Bereich über das Ende des Rings läuft. Der Resampler liest so ohne Kopie. Und die Zähler sind zugleich *Positionen*: Sie wachsen immer weiter und beginnen nie von vorn. Nur deshalb kann ein `NetReport` von „Position `k`“ sprechen.

== Der Seqlock <kap-nebenlaeufigkeit-seqlock>

Die Uhrenabbildung besteht aus vier Werten, die zusammengehören. Ein Atomic fasst sie nicht. Ein Ring passt nicht, weil nur der *neueste* Stand zählt und mehrere Threads ihn lesen. Dafür gibt es den Seqlock:

#auszug("clocksync/clock_sync.cpp", "void ClockSync::updateMapping(", markiert: ("s0 + 1", "s0 + 2"))

Ein Zähler wird vor dem Schreiben ungerade und danach wieder gerade. Der Leser liest den Zähler, dann die Werte, dann noch einmal den Zähler:

#auszug("clocksync/clock_sync.cpp", "std::optional<ClockMapping> ClockSync::mapping() const noexcept {", markiert: ("if (s0 & 1)", "== s0"))

Ist der Zähler ungerade oder hat er sich verändert, kam ein Schreiber dazwischen, und der Leser versucht es erneut, höchstens viermal. Danach gibt er auf, statt zu warten. Der Audiothread nimmt dann die vorige Abbildung, die höchstens einen Bruchteil einer Sekunde alt ist. Der Schreiber wartet nie.

#vorsicht[Auch die Werte selbst sind Atomics, obwohl sie nur mit `relaxed` gelesen werden. Gewöhnliche Variablen gleichzeitig zu lesen und zu schreiben ist in C++ undefiniertes Verhalten, selbst wenn man das Ergebnis danach wegwirft.]

== Zähler und Zustände

Statistiken des Audiothreads sind einzelne Atomics in `PlaybackStats`, auf eigenen Cache-Zeilen. Statische Prüfungen stellen sicher, dass sie auf der Zielplattform wirklich ohne Lock auskommen. Für die Statuszeile ist es unerheblich, ob zwei Zähler aus demselben Callback stammen.

Die Zähler des Empfangsthreads sind dagegen gewöhnliche Variablen. Der Hauptthread liest sie nicht direkt, sondern *bittet* den Empfangsthread mit `asio::post` um einen Schnappschuss und bekommt ihn auf demselben Weg zurück. So fasst nie mehr als ein Thread diese Variablen an.

== Geordnetes Ende <kap-nebenlaeufigkeit-ende>

#auszug("receiver/playback_session.cpp", "    reporter_->stop();", bis: "    loop_.drain();", markiert: ("player_.stop();", "worker_.join();"))

Die Reihenfolge folgt den Abhängigkeiten. Zuerst endet, wer nur beobachtet. Dann die Soundkarte; `player_.stop()` kehrt erst zurück, wenn kein Callback mehr läuft. Dann schreibt das Protokoll seine letzten Zeilen. Dann beendet sich der Empfang, und zwar *auf seinem eigenen Thread*, weil ihm der Socket gehört. Zuletzt die Uhr, von der beide gelesen haben.

== Prioritäten

Sende- und Empfangsthread bitten um Echtzeitpriorität. Jedes Betriebssystem kennt dafür etwas anderes: macOS eine Zusage über Periode und Rechenzeit, Linux die Klasse `SCHED_FIFO`, Windows eine besonders hohe Stufe. Unter Linux braucht das Programm dafür ein Recht, das ihm die systemd-Unit mit `LimitRTPRIO=95` gibt. Fehlt es, erscheint ein Hinweis, und das Programm läuft mit gewöhnlicher Priorität weiter.

Vergil wählt unter Linux die mittlere Stufe. Der Audiothread darüber soll Vorrang behalten.

== Nachweis

Dass ein Programm ohne Locks richtig ist, sieht man ihm nicht an. Deshalb gibt es mit `VERGIL_SANITIZE_THREAD` einen Build, in dem ThreadSanitizer jeden Speicherzugriff überwacht. Tests und Smoke-Test liefen damit ohne einen einzigen Bericht (@kap-werkzeuge-messungen). Das ist kein Beweis, aber der stärkste praktische Hinweis, den es gibt. Eine Lücke bleibt: Speicherbarrieren (`atomic_thread_fence`), wie sie der Seqlock benutzt, kennt ThreadSanitizer nicht. Deren Reihenfolge ist nur durch Nachdenken geprüft.

#fragen(
  [Warum genügt dem Schreiber für seinen eigenen Zähler `memory_order_relaxed`?],
  [Warum passt für die Uhrenabbildung kein Ring?],
  [Was tut der Audiothread, wenn der Seqlock viermal scheitert?],
  [Warum wird der Empfang auf seinem eigenen Thread beendet?],
  [Was würde passieren, wenn beide Zähler eines Rings in derselben Cache-Zeile lägen?],
)
