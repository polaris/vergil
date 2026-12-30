// Systemhandbuch: Vergil, synchronous audio over a local network.
// Build from the repository root, because the handbook reads the sources:
//     typst compile --root . docs/handbuch/handbuch.typ
// The guided tour through code and configuration is docs/tour/tour.typ.

#import "../vorlage.typ": *

#show: dokument.with(
  titel: "Vergil",
  untertitel: "Systemhandbuch: synchroner Ton in allen Räumen",
  autor: "Jan Deinhard",
  datum: "Dezember 2026",
  stand: "Stand: Audioprotokoll Version 3",
)

#include "kapitel/01-ueberblick.typ"
#include "kapitel/02-grundlagen.typ"
#include "kapitel/03-architektur.typ"
#include "kapitel/04-protokolle.typ"
#include "kapitel/05-uhren.typ"
#include "kapitel/06-sender.typ"
#include "kapitel/07-empfang.typ"
#include "kapitel/08-wiedergabe.typ"
#include "kapitel/09-nebenlaeufigkeit.typ"
#include "kapitel/10-steuerung.typ"
#include "kapitel/11-kalibrierung.typ"
#include "kapitel/12-betrieb.typ"
#include "kapitel/13-werkzeuge.typ"
#include "kapitel/14-entscheidungen.typ"
#include "kapitel/15-ausblick.typ"
#include "kapitel/16-antworten.typ"
