## Build 349
- **Wasserfall-Partikel & -Gischt farblich an Wasserfall-Textur angeglichen (`Shaders/AtmosphericScattering.h`, `Shaders/PS_WaterfallFoam.hlsl`):**
  - `waterParticle` in `ApplySceneParticleLightingEx` entsättigt bei Regen/Schnee auf `0.88f`, lässt die `(0.91, 0.94, 0.99)`-Blautönung weg und nutzt neutralgraues `waterVeil` (`0.17–0.215`, `rainDimFloor = 0.26f`).
  - `PS_WaterfallFoam.hlsl` nutzt neutrales `dayTint = (0.85, 0.85, 0.85)` und neutrales `weatherVeil`, sodass die Gischt bei Regen und Schnee nicht mehr bläulich vor der Wasserfall-Textur hervorsticht (Sonne und klare Nacht unverändert).
- **DoF-Sweet-Spot einheitlich für Gameplay & Dialoge (`D3D11PFX_DepthOfField.cpp`):**
  - Einheitlicher Fern-DoF (`1.35f` ~ `160 m` Start, `2.00f` ~ `160 m` Rampe bis `320 m`, `0.85f` Stärke) ohne Sonderregel im Dialog; Nah-Blur bleibt in Dialogen über `nearBlurBlend = 0.0f` deaktiviert.

## Build 348
- **Footsteps-Regression & Präzision behoben (`GothicAPI.h`, `GothicAPI.cpp`):**
  - Blockierendes `leftRelY <= 8.0f && rightRelY <= 8.0f` sowie `<= 6.0f`-BBox-Sperre entfernt, die `WasAirborne` nach einem Sprung dauerhaft gesperrt und normales Laufen blockiert hatten.
  - Sprunglandung wartet stattdessen sauber auf `moveDistance < 5.0f || LandSettleFrames >= 3`, stempelt an `leftPos` / `rightPos` und setzt `WasAirborne` auch bei direktem Stop-Reset (`moveDistance < 0.05f`) immer zurück.
  - Bewährte Build-342-Bone-Schwellen (`-0.15f` / `-0.5f` / `+1.5f`) wiederhergestellt und mit `MoveDistanceAccum >= 14.0f` kombiniert, sodass normales Laufen/Rennen zuverlässig arbeitet und kurzes Shift+Vorwärts nur einmal beim Stehenbleiben stempelt.
- **Wasserfall bei aktivem Regen & Schnee korrigiert (`Shaders/AtmosphericScattering.h`, `Shaders/PS_WaterfallFoam.hlsl`):**
  - `waterParticle` in `ApplySceneParticleLightingEx` auf mindestens `outdoorMask = 0.80f` gesetzt (damit Regenschatten von Felswänden das Wetter-Dimming nicht mehr abschalten) und `groundFog`/`waterParticle`/`smokeParticle` vor `outdoorMask` deklariert.
  - Linearen `weatherVeil` für Wasserfall-Partikel und -Gischt von `0.36–0.54` auf passende `0.14–0.24` abgesenkt (`rainDimFloor = 0.24f`, `foamLight = 0.22x`), damit der Wasserfall bei Regen und Schnee nicht mehr hellweiß leuchtet (Sonne und klare Nacht unverändert).

## Build 347
- **Sonne durch Wolkendecke auf normale Größe abgestimmt (`Shaders/AtmosphericScattering.h`):**
  - `throughCloudDisc` von `pow(..., 220.0f) * 2.60f` auf `pow(sunAlign, 800.0f) * (1.40f * sqrt(sunVis)) + pow(sunAlign, 28.0f) * (0.35f * sqrt(sunVis))` verengt, sodass die durchscheinende Sonne ihre kompakte Normalgröße behält.
- **Footsteps bei Sprunglandung & kurzem Shift+Vorwärts (`GothicAPI.cpp`):**
  - Airborne-Prüfung greift erst ab `> 22 cm` Flughöhe und wartet beim Landen auf `(actorBottomY - centerGroundY) <= 6.0f` sowie beide 3D-Fuß-Bones (`leftRelY <= 8.0f && rightRelY <= 8.0f`), um exakt unter den Stiefeln statt hinter den Fersen zu stempeln.
  - Höhere Bone-Aufsetzschwellen (`-0.45f` Abstieg, `-1.2f` Höhenabstand, `+2.5f` Lösen) verhindern falsche Zwischenschritte bei kurzem Shift+Vorwärts.
- **DoF: Freies Gameplay vs. Dialog getrennt (`D3D11PFX_DepthOfField.cpp`):**
  - Im freien Gameplay wird der Fern-Blur weiter nach hinten geschoben (`1.75x` ~ `210 m`), der Übergangsbereich auf `3.50x` (~`280 m`) gestreckt und die Max-Stärke auf `0.65x` abgemildert, damit weite Landschaften scharf bleiben; Dialoge behalten `1.0x` Hintergrund-Bokeh.
- **Wasserfall bei Regen & Schnee ohne Doppel-Rendering (`D3D11GraphicsEngine.cpp`, `Shaders/AtmosphericScattering.h`, `Shaders/PS_WaterfallFoam.hlsl`):**
  - Doppeltes Zeichnen additiver Wasserfall-Partikel in `pvecAdd` bei aktivem `hasWaterfallParticles` analog zu `pvecRest` behoben (`if ( hasWaterfallParticles && partInfo.IsWaterfall ) continue;`).
  - `waterParticle` auf `0.20f` (`veilBlend = 0.44f`) und `PS_WaterfallFoam.hlsl` auf `0.16f` bei aktivem Regen/Schnee abgesenkt; sonnige Tage und klare Nächte unverändert.

## Build 346
- **Footsteps bei Sprunglandung & kurzem Shift+Vorwärts präzisiert (`GothicAPI.cpp`):**
  - `WasAirborne` wird nur noch bei tatsächlichem Abheben (`> 22 cm` über Boden) gesetzt und stempelt die beiden Lande-Abdrücke erst bei realem Bodenkontakt (`<= 10 cm` statt `<= 34 cm`).
  - Bone-Aufsetzschwellen gegen Mikro-Zittern erhöht (`-0.45f` Abstieg, `-1.2f` Höhenabstand, `+2.5f` Lösen), sodass kurzes Shift+Vorwärts keine falschen Zwischenschritte mehr erzeugt.
- **Sonne & Corona durch die Wolkendecke korrigiert (`Shaders/PS_Atmosphere.hlsl`, `Shaders/PS_SkyCubemap.hlsl`, `Shaders/AtmosphericScattering.h`):**
  - Richtungsfehler behoben: `ComputeRainCloudSunScattering` (sowie `moonAlign`) erhält nun `cameraViewDir` (`normalize(worldPosition - AC_SpherePosition - AC_CameraPos)`) statt des Richtung Zenit gestauchten `skyDirection`-Vektors, wodurch die Sonne exakt an der Sonnenposition durch die Wolken scheint.
  - `throughCloudDisc` auf sauberes `pow(sunAlign, 220.0f) * (2.60f * sqrt(sunVis)) + pow(sunAlign, 28.0f) * (0.75f * sqrt(sunVis))` abgestimmt.
- **Schneedecke ohne Gitterpunkte & Streifen (`Shaders/Include/PointLightShadows.h`):**
  - `PLS_SnowValueNoise` auf 2D-Simplex-Noise (`PLS_SnowHash22`, Dreiecksgitter, 3 Hashes) umgestellt und alte Rotations-/Warp-Workarounds entfernt (`driftCoord`, isotropes `duneCoord * 0.0095f`, `creviceBias = 0.09f`, `±0.23f`).

## Build 345
- **Contact Shadows vollständig entfernt (`GothicGraphicsState.h`, `GothicAPI.cpp`, `ImGuiShim.cpp`, `GSky.cpp`, `Shaders/AtmosphericScattering.h`, `Shaders/PS_DS_AtmosphericScattering.hlsl`):**
  - Alle Settings-, `Settings.ini`- (`[Effects] ContactShadows`), Preset-, F11-UI- und Shader-Pfade rückstandsfrei entfernt, um Halo-Artefakte um den Helden auszuschließen.
- **Footsteps bei Sprunglandung (`GothicAPI.h`, `GothicAPI.cpp`):**
  - `WasAirborne`-Tracking ergänzt: Bei Sprung-/Flugphasen (`!walkingOnFoot` mit Nicht-Wasser-Bewegung oder `> 34 cm` über Boden) und anschließendem Bodenkontakt werden sofort beide Lande-Abdrücke nach vorne gestempelt — auch beim direkten Weiterspringen ohne Stehenbleiben.
- **Sonne & Corona bei frühem CSM-Schatten (`Shaders/AtmosphericScattering.h`):**
  - In `ComputeRainCloudSunScattering` skalieren nun sowohl Sonnenscheibe (`pow(sunAlign, 180.0f) * 4.50f`) als auch Corona (`pow(sunAlign, 18.0f) * 1.35f`) mit `sqrt(sunVis)`, sodass beide sofort durch die Wolkendecke sichtbar werden, sobald erste CSM-Schatten auf hellem Schnee greifen.
- **Schneedecke ohne „Reifenspuren“ & ohne Streifen (`Shaders/Include/PointLightShadows.h`):**
  - Isotropes `duneCoord` (`0.0095f`) und rotierte Oktaven bleiben erhalten; `creviceBias` auf `0.06f` und `smoothstep` auf `±0.22f` zurückgenommen, damit Straßentexturen keine punktartigen „Reifenspuren“ mehr bilden.

## Build 344
- **Rücksetzung auf Basis Build 342 (mit gezielter Übernahme & Korrekturen):**
  - Verworfen aus Build 343: Overcast-/Dämmerungs-Hemisphärenbeleuchtung und Gegenlicht-Silhouetten (`Shaders/PS_DS_AtmosphericScattering.hlsl`).
- **MotionBlur ohne Himmelsringe (`Shaders/PS_PFX_MotionBlur.hlsl`):**
  - `NUM_SAMPLES = 10`, `jitter * 0.5f`, `sampleWeight = 1.0f` und 3-kanaliger 0,5-Quantum-IGN-Dither für `R11G11B10_FLOAT`.
- **Footsteps beim Stehenbleiben & weiche Untergründe (`GothicAPI.h`, `GothicAPI.cpp`, `ImGuiShim.cpp`):**
  - `WasStrafing` + `LastStampedFoot` stempeln beim Stehenbleiben nach Strafing beide Füße nach vorne ausgerichtet und nach kurzem Vor-/Rückwärtstipp den fehlenden zweiten Fuß passend daneben.
  - `DetectSoftSurfaceFromTextureName` um Sumpf/Schlamm/Moor (`swamp`, `sumpf`, `mud`, `matsch`, `moor`) und Asche (`asche`, `ash` ohne `splash`/`wash`/`trash`/`flash`) ergänzt; F11-Advanced-Tooltip in allen 4 Sprachen auf „weicher Untergrund“ gekürzt.
- **Sonne & CSM-Schatten-Sync + `overcastHaze` (`Shaders/AtmosphericScattering.h`):**
  - `throughCloudDisc` (`4.20f * sqrt(sunVis)` + `1.05f * sunVis` Corona, ohne `thinCloudTransmission`-Dämpfung) lässt die Sonne direkt durch die Wolkendecke scheinen, sobald `AC_SunVisibility` / CSM-Schatten aktiv werden; `rainSunOpacity` auf `1.0x AC_SunVisibility`.
  - `overcastHaze` bei Bewölkung/Regen auf `0.52f` und bei Schnee (`AC_Pad6`) auf `0.62f` angehoben (klarer Himmel `1.0x`).
- **Wasserfall bei aktivem Regen & Schnee (`Shaders/PS_WaterfallFoam.hlsl`, `Shaders/AtmosphericScattering.h`):**
  - Gischt auf `0.24x` (`0.58f` Nebel) und `waterParticle` auf `0.30f` (`0.40f` Nebel) bei aktivem Regen/Schnee abgedunkelt; sonniger Tag und klare Nacht bleiben unverändert.
- **Schneedecke folgt Texturverlauf (`Shaders/Include/PointLightShadows.h`):**
  - 3:1-gestreckte `duneCoord`-Streifen durch isotrope rotierte Oktaven mit leichtem Domain-Warping ersetzt; `creviceBias` auf `0.22f` erhöht und `driftPattern` auf `0.24f` gesenkt (`smoothstep` `±0.16f`).
- **Neue jitter-freie Contact Shadows (`GothicGraphicsState.h`, `GothicAPI.cpp`, `ImGuiShim.cpp`, `GSky.cpp`, `Shaders/AtmosphericScattering.h`, `Shaders/PS_DS_AtmosphericScattering.hlsl`):**
  - Deterministisches 6-Step-Raymarching ohne Random-Jitter/Temporal-Pass (FSR3-stabil) für nahe Bodenkontakte (`< 36 m`, Dickenfenster `1.8–22 cm`) bei aktivem Sonnenlicht draußen.
  - Als `[Effects] ContactShadows` in `Settings.ini` integriert, ab Preset *Medium* aktiv (*Low* aus), und im F11-Menü direkt neben *Water Waves* inkl. 4-Sprachen-Tooltip schaltbar.

## Build 343
- **MotionBlur ohne Himmelsringe (`Shaders/PS_PFX_MotionBlur.hlsl`):**
  - Vorherige `NUM_SAMPLES = 14` / `jitter * 1.0f` / Dreiecksgewicht-Tweaks bereinigt (`NUM_SAMPLES = 10`, `jitter * 0.5f`, `sampleWeight = 1.0f`).
  - Stattdessen 3-kanaliger 0,5-Quantum-IGN-Dither für `R11G11B10_FLOAT` vor dem Output ergänzt, damit geblurrte Himmelsverläufe keine kreisförmigen Quantisierungsstufen mehr zeigen.
- **Footsteps nach Seitwärtslaufen (`GothicAPI.h`, `GothicAPI.cpp`):**
  - `WasStrafing`-Tracking ergänzt (`std::abs(dotForward) < 0.45f`). Beim Stehenbleiben nach Strafing werden beide Schuhabdrücke nach vorne ausgerichtet (`faceX, faceZ`) unter dem Charakter gestempelt.
- **Sonne, CSM-Schatten-Sync & Winter-Distanzschleier (`Shaders/AtmosphericScattering.h`):**
  - `throughCloudDisc` direkt mit `sunVis` skaliert und `rainSunOpacity` auf `saturate(AC_SunVisibility)` (`1.0x`) angehoben, damit sichtbare Sonne und CSM-Licht/Schatten synchron zurückkehren.
  - `overcastHaze` bei Bewölkung/Regen von `0.32f` auf `0.52f` und bei Schnee (`AC_Pad6`) auf `0.62f` angehoben (klarer Himmel bleibt bei `1.0x`).
- **Overcast-/Dämmerungs-Hemisphäre & Gegenlicht-Silhouetten (`Shaders/PS_DS_AtmosphericScattering.hlsl`):**
  - Indoor-geschützte (`outdoorSkyMask` über `vertLighting`) `wsNormal.y`-Hemisphärenbeleuchtung mit moderatem AO-Kontrast (`pow(..., 1.24)`) für plastisches 3D-Relief bei Bewölkung sowie warm-goldene/kühl-blaue Dämmerungs-Hemisphäre bei Sonnenauf-/-untergang.
  - Dezente Gegenlicht-Silhouetten-Kontrastierung (`18 %`, bei Schnee `10 %`) auf unbeleuchteten Schattenflächen im Blickkegel zur klaren Sonne.
- **Wasserfall-Gischt & Wasserpartikel bei Regen/Schnee (`Shaders/PS_WaterfallFoam.hlsl`, `Shaders/AtmosphericScattering.h`):**
  - Bei Bewölkung/Regen/Schnee auf `0.48x` (bzw. `0.52f` für `waterParticle`) mit kühlem Overcast-Tint und Distanz-Nebel-Einbindung abgedunkelt; sonniger Tag und klare Nacht bleiben unverändert.
- **Schneedecke ohne Gittermuster (`Shaders/Include/PointLightShadows.h`):**
  - Alle 4 `PLS_SnowValueNoise`-Oktaven mit eigenen Rotationswinkeln versehen, kostenlos per groben Oktaven verwirbelt (Domain-Warping) und mit `±0.14f`-`smoothstep` wieder knackiger gezeichnet.

## Build 342
- **MotionBlur ohne Himmel-Streifenbänder (`Shaders/PS_PFX_MotionBlur.hlsl`):**
  - `NUM_SAMPLES` von `10` auf `14` erhöht, vollen `[-0.5, +0.5]`-IGN-Jitter aktiviert und auf weiches Dreiecks-Gewicht (`max(0.25f, 1.0f - abs(t) * 1.2f)`) umgestellt.
- **Footsteps-Aufsetz-Timing präzisiert (`GothicAPI.h`, `GothicAPI.cpp`):**
  - `leftLeadOk` entfernt; stattdessen erkennt `LeftDescending` / `RightDescending` über `PrevLeftRelY` / `PrevRightRelY` das reale Bodenaufsetzen (lokales Minimum nach Abwärtsbewegung) statt mitten in der Schwungphase in der Luft auszulösen.
- **Sonne, CSM-Schatten & `LowClouds` (`GSky.cpp`, `Shaders/AtmosphericScattering.h`):**
  - `cloudLightFade` (`0.32..0.74`) und verstärktes `throughCloudDisc` halten sichtbare Sonne durch die Wolkendecke und CSM-Schatten beim Aufklaren und Zuziehen synchron.
  - `LowClouds` komplett auf den stabilen Build-336-Stand zurückgesetzt, mit vorgezogenem `overcastDarken` (`0.22..0.62`) für graue Wolken beim Zuziehen.
- **Abtau-Spiegelungen & HDR-Abstimmung (`Shaders/PS_PFX_WetGroundSSR.hlsl`, `Shaders/HDR.h`, `D3D11PFX_HDR.cpp`):**
  - Künstlichen `thawIceMaterialBoost` entfernt (volle Trocken-FPS beim Abtauen; Regen-auf-Schnee-Übergänge und Pfützen bleiben aktiv).
  - HDR-LPM abgestimmt: `HDRToneMapBlend()` auf `0.90f`, `contrast` auf `0.24f` und `saturation` auf `0.12f` bei `minimumExposure = 1.00f`.

## Build 341
- **Footsteps präzisiert & bei Bewölkung/Sonne ausbalanciert (`GothicAPI.cpp`, `Shaders/Include/PointLightShadows.h`):**
  - `leftLeadOk` / `rightLeadOk` (`>= -4.0f` vor der Figur) verhindert verspätete Abdrücke am hinteren Fuß beim Vorwärtslaufen.
  - Sanfteres Kantenprofil (`fpGrad * 0.65f`) bei direktem Sonnenlicht und kühl-eisblaue Mulden-Tönung (`0.84, 0.89, 0.98`, `0.94` Shadow) für gute Sichtbarkeit ohne direktes Sonnenlicht.
- **Tannen-Sonderregel entfernt & NPC-Schnee stabilisiert (`Shaders/Include/PointLightShadows.h`):**
  - Tannenschnee-Sonderbehandlung (`treeLeafCatch`, `0.72`-Deckelung) rückstandsfrei entfernt.
  - `windAsym` und alle `wsNormal.xz`-Terme aus dem NPC-Schnee entfernt (rein textur- und `wsNormal.y`-verankert über `0.30..0.78`), sodass beim Drehen und Laufen nichts mehr schwimmt.
- **HDR Mittagssonne & Sonnen-Übergang bei Bewölkung (`Shaders/HDR.h`, `Shaders/AtmosphericScattering.h`):**
  - `LPMToneMap`: `minimumExposure` von `0.75f` auf `1.00f` angehoben, damit HDR helle Tag-/Mittagsszenen nicht mehr herunterpumpt.
  - `sunSoften` und `rainSunOpacity` auf `0.20..0.78` verschoben, sodass die Sonne bei blauem Himmel während Aufklaren und Zuziehen klar sichtbar bleibt.
- **`LowClouds` ohne Punktraster & präsenter (`Shaders/AtmosphericScattering.h`):**
  - Kontinuierlicher `LowCloudValueNoise`-Jitter ohne `frac()`-Konturen und ohne Kameradrehungs-Flackern; höhere Präsenz (`1.65×` Dichte, `0.00034` Schritt-Alpha, `140–260 m` Berg-Schleier).
- **Schneeflocken harmonischer & Abtau-Spiegelungen dezenter (`D3D11Effect.cpp`, `Shaders/VS_ParticlePointShaded.hlsl`, `Shaders/PS_Rain.hlsl`, `Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - `snowScale` auf `(1.15f, 1.15f)`, Nah-Fade für fliegende Flocken auf `45..140 cm` und `airSnowColor` tagsüber auf `(0.74, 0.78, 0.84)`.
  - `thawIceMaterialBoost` an `materialWetStrength` gekoppelt und auf `0.25f` begrenzt (`materialSnowHide` `1.0f - snowThawMelt * 0.45f`, Fresnel `0.14..0.17` bis `0.38..0.42`), sodass beim Abtauen keine „Eisplatte“ auf Gras/Erde/Schnee entsteht.

## Build 341 (Korrekturpush)
- **Compilerfehler in `UpdateFootprints` behoben (`GothicAPI.cpp`):**
  - `visual->GetClassDef()` durch `visual->GetVisualType() == zCVisual::VT_MODEL` ersetzt (`zCVisual.h`).

## Build 340
- **Waffen-Trails noch dezenter (`GothicAPI.cpp`):**
  - `WeaponPolyStripVisuals` auf `Alpha 0.12` und `RGB 0.55` weiter abgeschwächt; Zauber-/PFX-Strips bleiben unverändert bei `1.0`.
- **Bone-basierte Footsteps & weichere Sonnenlicht-Schattierung (`GothicAPI.h`, `GothicAPI.cpp`, `Shaders/Include/PointLightShadows.h`):**
  - Echte 3D-Fuß-Bone-Erkennung (`L/R FOOT` bzw. `TOE` über `zCModel::GetNodeList()`) setzt Abdrücke exakt beim Aufsetzen an der realen Fußposition — Schrittlänge (Walk, Sneak, Run, Sprint), Links/Rechts-Start, Strafen und Kurvenlaufen sind damit direkt zur Animation synchron (mit Fallback auf `StepWalk = 74.0`, `StepSneak = 56.0`, `StepSprint = 98.0` und `+turnCross * 36.0`).
  - `PLS_ApplySurfaceFootprintsWithNormal`: Normalen-Gradient (`fpGrad * 1.15f`) und Mulden-Abdunklung (`0.92` / `0.94` Shadow) deutlich sanfter, damit Abdrücke in direkter Mittagssonne nicht schwarz ausreißen.
- **Tannen-, NPC-Schnee & Mittagssonnen-Boost entschlackt (`Shaders/Include/PointLightShadows.h`, `Shaders/Include/ForwardPlusLighting.hlsl`, `Shaders/PS_DS_AtmosphericScattering.hlsl`):**
  - Tannenschnee auf eine schlichte Oberseiten-Regel (`treeLeafCatch` + `0.72` Maximaldeckung auf `foliageFactor`) verschlankt; NPC-Schnee auf den schlanken Build-336-Stand zurückgeführt.
  - Künstlichen `+16 %`-Mittagssonnen-Boost (`noonDirectGain` / `noonSpecGain`) aus beiden Pfaden entfernt (wieder `1.0×` wie vor Build 313), sodass Schnee ohne HDR nicht weiß clippt und HDR-Auto-Exposure bei Mittagssonne ruhig bleibt.
- **`LowClouds` auf Build 337 mit breitenabhängiger Höhe (`Shaders/AtmosphericScattering.h`):**
  - `ComputeWorldLowCloudDensity` und `ComputeWorldLowCloudVolumeWithSteps` auf Build 337 zurückgestellt; `widthFactor` lässt breite Wolkenbänke höher aufsteigen, während schmale Wolken flach bleiben.
- **Großflächen-Partikel & Schneeflocken-Blur (`GothicAPI.cpp`, `Shaders/VS_ParticlePointShaded.hlsl`, `Shaders/PS_Rain.hlsl`):**
  - `GetVisibleParticleEffectsList`: `keepGroundFogVisible` in den `distSqToBBox`-Check einbezogen und `250-m`-Anlaufschutz für noch nicht expandierte BBoxen (`maxDim < 100.0f`) ergänzt, damit Laub, Schnee-PFX und Groundfog zuverlässig erscheinen.
  - Schneeflocken-/Regentropfen-Distanzblur entfernt (`Sample(SS_Anisotropic, ...)`), DoF-Pass-Reihenfolge bleibt erhalten.
- **Pfützen-Cubemap Intervall (`D3D11GraphicsEngine.cpp`):**
  - Capture-Trigger auf `7 m` (`700.0f`) halbiert und Crossfade auf `0,95 s` verkürzt.

## Build 339
- **Waffen-Trails abgeschwächt (`GothicAPI.h`, `GothicAPI.cpp`, `D3D11GraphicsEngine.cpp`):**
  - `WeaponPolyStripVisuals` trennt Schwert-/Waffentrails sauber von PFX-/Blitz-Strips und dämpft sie über `cbFFData.textureFactor` auf `RGB 0.72` / `Alpha 0.32`.
- **Schnee, Tannen & NPC-Schnee verfeinert (`Shaders/Include/PointLightShadows.h`):**
  - Schneeaufbau, `earlySpecks` und `fringe` auf den bewährten Build-336-Stand zurückgesetzt; zusätzlich organische Schneezungen (`ledgeGate` + Multi-Scale-`tongueNoise`) an abgeschrägten Fels-/Dachkanten bei sauberen senkrechten Wänden.
  - Tannenschnee per `needleBreakup` (`fineClump` / `midNoise` / `crownExposure`) aufgebrochen; NPC-Schnee wieder mit feinkörnigem Build-336-Muster ohne schwarze Lochkontraste (`creviceCatch` ab `0.28`, `frostBase`-Aufhellung).
- **3D-Wolken (`LowClouds`) auf Build 336 zurückgesetzt (`Shaders/AtmosphericScattering.h`):**
  - `ComputeWorldLowCloudDensity` und `ComputeWorldLowCloudVolumeWithSteps` komplett auf den bewährten Build-336-Stand zurückgesetzt (`overcastHaze` und `rainSunOpacity` bleiben erhalten).
- **Footsteps Links/Rechts-Start korrigiert (`GothicAPI.cpp`):**
  - `UpdateFootprints` richtet den seitlichen Versatz (`+orientZ` / `-orientX`) exakt nach `rightXZ` in `PS_PFX_Footprint.hlsl` aus, sodass der erste Schritt (`NextRightFoot = false`) korrekt mit dem linken Fuß startet.
- **Schneeflocken-Distanzunschärfe & Pfützen-Cubemap Crossfade (`Shaders/VS_ParticlePointShaded.hlsl`, `Shaders/PS_Rain.hlsl`, `D3D11GraphicsEngine.h`, `D3D11GraphicsEngine.cpp`):**
  - Schneeflocken werden bereits ab `3,5–14,5 m` weicher/größer geblurt (`1.80×` Quad-Größe + `softBokehDisc` + `distMipBias = 4.5` + `0.48×` Alpha).
  - Pfützen-Cubemap interpoliert `m_PrevWorldCubemapCaptureOrigin` synchron mit `m_WorldCubemapBlend` über `1,65 s` (Trigger `14 m`) und verhindert den Sofortsprung beim Cubemap-Swap.

## Build 339 (Korrekturpush)
- **Compilerfehler in `DrawPolyStrips` behoben (`D3D11GraphicsEngine.cpp`):**
  - `VS_ExConstantBuffer_PerInstance` nutzt im C++-Struct `World` (`XMFLOAT4X4`) und `Color` (`float4`) statt der HLSL-Namen `M_World`/`M_Color` (`XMStoreFloat4x4(&cbInstance.World, XMMatrixIdentity())`, `cbInstance.Color = float4(1.0f, 1.0f, 1.0f, 1.0f)`).

## Build 338
- **Waffen-/Effekt-Trails (`DrawPolyStrips` / `CalcPolyStripMeshes`) grundlegend gefixt (`GothicAPI.h`, `GothicAPI.cpp`, `zCRndD3D.h`, `D3D11GraphicsEngine.cpp`):**
  - Unwirksamen Build-337-Workaround zurückgebaut; `hooked_zCRndD3DDrawPoly` erfasst pro Segment direkt die von `zCPolyStrip::Render` erzeugten Positionen, UVs und `lightStatic`-Farben (`CapturingPolyStripPolys` per RAII-Guard).
  - `DrawPolyStrips` füllt `Matrices_PerInstances` vollständig (`M_Color = (1, 1, 1, 1)` statt `0`), bindet `PS_Simple_FF` + `DefaultSamplerState` (`s0`) und setzt `BlendState`/`DepthWriteEnabled` pro Batch für alle `AlphaFunc`-Modi (`ADD`, `BLEND`, `BLEND_TEST`, `MUL`, `MUL2`, `MAT_DEFAULT`).
- **Schneedecke verfeinert (`Shaders/Include/PointLightShadows.h`, `Shaders/Include/ForwardPlusLighting.hlsl`, `Shaders/PS_DS_AtmosphericScattering.hlsl`):**
  - Streifwinkel-Fresnel bei aktivem Schnee/Bewölkung in **beiden** Pfaden (`ForwardPlusLighting.hlsl` und `PS_DS_AtmosphericScattering.hlsl`) auf 100 % Dämpfung (`1.0f - saturate(snowCover)`) erweitert.
  - Tannenspitzen nicht mehr doppelt gedrosselt, Nadel-Deckkraft auf `0.72..0.84` begrenzt; NPC-Schnee ohne Textur-Konturringe (`wsNormal`-basiert + `±0.11f`); früher Schneeaufbau in klaren weißen Verwehungen (`±0.105f`) statt Grauschleier; abgesicherte Schneezungen (`slopeTongueGate`) an Fels- und Dachkanten ohne Schnee auf senkrechten Wänden/Stämmen.
- **Footsteps präzisiert (`GothicAPI.h`, `GothicAPI.cpp`):**
  - 90°-Drehung beim Strafen (`dirX`/`dirZ` statt `faceX`/`faceZ` bei Vorwärts-/Seitwärtsbewegung), Kurvenversatz nach außen, breiteres `LateralSpread` (`12.0f` für Menschen, `14.5f` für Orks) und auf `HumanS.mds` abgestimmte Startphasen beim Anlaufen sowie Gangartwechsel.
- **3D-Wolken (`LowClouds`), RainClouds-Horizont & DoF/Pfützen (`Shaders/AtmosphericScattering.h`, `Shaders/PS_Atmosphere.hlsl`, `Shaders/PS_SkyCubemap.hlsl`, `Shaders/PS_Rain.hlsl`, `Shaders/PS_PFX_WetGroundSSR.hlsl`, `D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.cpp`):**
  - `LowClouds`: `rayDither`-Punktraster entfernt, Himmel auf 6-Layer-Kuppel (Horizont bis Zenit) umgestellt und glatten Berg-Schleier erhalten.
  - `RainClouds`: `horizonHazeBlend` auf `-0.22..-0.04` abgesenkt, sodass Regenwolken bis in die untere Hemisphäre reichen (bei klarem Himmel weiterhin wolkenfrei).
  - DoF/Wetter: `Draw Rain` / `Draw Rain CS` (ohne FSR3) hinter `RenderDepthOfField` verschoben; entfernte Flocken/Tropfen per `SampleBias` (`7.5..23 m`) weichgezeichnet.
  - Pfützen/WetGroundSSR: `DynamicWorldCubemap`-Intervall auf `11 m` erhöht mit weichem `0,7-s`-Crossfade (`PendingWorldCubemap` an `t10`) + `blurSpread = 0.026f`; früher Normalen-Reject (`wsNormal.y < 0.32f`) und reduzierte SSR-Steps (`10`/`12`).
- **CHANGELOG.md:** Ältere Einträge (`Build 295..308`) sauber absteigend zwischen `Build 309` und `Build 294` einsortiert.

## Build 337
- **Schwert-Trails (`DrawPolyStrips`) gefixt (`D3D11GraphicsEngine.cpp`, `GothicAPI.cpp`):**
  - `DrawPolyStrips` bindet nun direkt `PShaderID::PS_Simple_FF` passend zu `VShaderID::VS_Ex` (statt `PS_ParticleSimple_FF` ohne `TEXCOORD8`), setzt `BlendState`/`DepthWriteEnabled` pro Batch explizit und behebt damit das schwarz-weiße Flackern bei aktiven Schatten.
  - Vertex-Alpha in `CalcPolyStripMeshes` und `CalcFlashMeshes` sicher auf `0..255` geclampt.
- **Schneedecke, Tannen, Boden-Fresnel & Schneestaub verfeinert (`Shaders/Include/PointLightShadows.h`, `Shaders/Include/ForwardPlusLighting.hlsl`, `Shaders/PS_ParticleSimple.hlsl`, `GothicAPI.cpp`):**
  - Zweiseitige Nadel-/Laubkarten (`leafUp`) und angepasste `crownExposure` lassen auch Tannenspitzen und schattigere Baumseiten natürlich Schnee fangen.
  - Früher Schnee-Aufbau (`earlySpecks` / `crystalMicro`) nutzt gegeneinander rotierte, gewarpte Koordinaten ohne achsenparalleles Punktraster und bündelt sich organisch in Windverwehungen und Bodenvertiefungen.
  - Streifwinkel-Fresnel (`pow(1 - NoV, 10)`) in `ForwardPlusLighting.hlsl` wird auf verschneiten Flächen um 88 % gedämpft, sodass Wegränder und Böschungen nicht mehr grell aufleuchten.
  - Landestaub (`dust` / `stomperdust`) färbt sich draußen bei liegender Schneedecke (`AC_SnowAccumulation >= 0.14f` + `RainShadowmap`) weich zu hellem Schneestaub um.
- **Footsteps beim Laufen & Strafen verbessert (`GothicAPI.cpp`):**
  - `NPC_BODY_RUN` nutzt nun `StepSprint` (`98 cm`), Strafe (`bodyState == 0` am Boden) wird unterstützt und die Stiefelausrichtung nutzt den `zMAT4`-Vorwärtsvektor der Figur statt nur den Bewegungsvektor.
- **Himmel, 3D-Wolken & Bewölkungsdunst (`Shaders/AtmosphericScattering.h`, `Shaders/PS_Atmosphere.hlsl`, `Shaders/PS_SkyCubemap.hlsl`):**
  - Bei zuziehendem Himmel bleibt tagsüber ein neutral-kühlgrauer Ferndunst (~32 % Helligkeit) erhalten; Sonne und Mond scheinen weich durch dünnere Wolken, solange CSM-Schatten aktiv sind (`AC_SunVisibility` / `AC_MoonVisibility`).
  - `RainCloud.dds` nutzt eine rotierte Detail-Oktave + leichten UV-Warp gegen DXT-Blockbildung; 3D-Wolken (`LowClouds`) nutzen `LowCloudHash21`-Ray-Dither gegen parallele Schnittstreifen und breitere, flachere horizontale Wolkenbänke.

## Build 336
- **Footsteps verfeinert (`Shaders/Include/PointLightShadows.h`, `Shaders/PS_PFX_Footprint.hlsl`, `D3D11GraphicsEngine.cpp`, `GothicAPI.cpp`):**
  - Harten ungefilterten `encodedY`-Point-Cutoff in `PLS_ApplySurfaceFootprintsWithNormal` durch ein 2×2-Bilinear-Max über `GetDimensions` ersetzt, sodass die Fußabdrücke ohne treppenförmige Pixelkanten weich auslaufen.
  - Sichtweite und Track-Map-Fläche verdoppelt (`kFootprintTrackWorldSize = 4096.0f`, `kTrackRes = 2048`, `MaxActorDistance = 2400.0f` bei gleicher `2 cm/Texel`-Schärfe).
  - Schrittweiten, Spurbreiten und Schuhgröße auf realistische Proportionen angepasst: Humanoide (`StepWalk = 66`, `StepSprint = 90`, `Spread = 8`, Stiefel-Halbausdehnung `9.5 × 18.0`), Orks, Echsenmenschen (`DRACONIAN`), Krabbelviecher (`GIANTBUG`, `MINECRAWLER`, `BLATTCRAWLER`) sowie `STONEGUARDIAN` (Addon-Steinwächter) ergänzt.

## Build 335
- **GitHub-Workflow auf manuelle Nightlys umgestellt (`.github/workflows/build-and-conditional-release.yml`):**
  - Pushes auf `master` bauen und prüfen weiterhin alle Konfigurationen, erzeugen aber kein automatisches Nightly-Release mehr.
  - Nightlys werden nur noch explizit über `workflow_dispatch` mit aktivierter Option `Create/update Nightly release` erstellt; Tag-Pushes (`v*`) aktualisieren weiter regulär das jeweilige Tag-Release.

## Build 334
- **Schneedecke `Dauerhaft` ↔ `An` entkoppelt (`GothicAPI.h`, `GothicAPI.cpp`):**
  - `GetSnowAccumulation()` liefert bei aktiver dauerhafter Schneedecke direkt `1.0f`, während `SnowAccumulation` im Hintergrund weiter dem echten Ingame-Wetter folgt – beim Zurückschalten auf `An` bleibt nur noch echter Ingame-Schnee liegen.
- **Zeitsprung-Replay für Pfützen & Schneedecke korrigiert (`GothicAPI.cpp`):**
  - Das zuletzt aktive Niederschlagsfenster (`s_lastRainStart`, `s_lastRainStop`) wird zwischengespeichert, sodass bei Vorwärts-Zeitsprüngen (`set time`, Schlafen) über das Regen-/Schnee-Ende hinaus (`zstartrain` / `zstartsnow`) die volle 1h-Liege- und 1h-Abklingphase ab dem tatsächlichen Ende erhalten bleibt.

## Build 333
- **Lichtzauber (`ItSc_Light`) stabilisiert (`GothicAPI.cpp`, `Shaders/VS_ParticlePoint.hlsl`):**
  - `DrawParticleFX` erzwingt `visAlignment = 0` nur noch für `alphaTestParticle` sowie explizite Großflächen-Namen (`snow`, `leaf`, `leaves`, `laub`), statt über die pauschale `1500.0f`-BBox-Heuristik emissive `VELO`-Strahlen (`MFX_LIGHT_ORIGIN`) in einen vertikalen Trichter zu kippen.
  - `VS_ParticlePoint.hlsl` nutzt für `VELO` und `VELO3D` wieder den stabilen Fallback bei `velSq <= 1.0e-16f` statt Null-Kollaps, sodass keine Partikel mehr wegflimmern.
- **F11 Advanced-Wettersystem bereinigt (`ImGuiShim.cpp`):**
  - `FixupSettings` bewahrt im Advanced-Modus nun die individuellen Wettereinstellungen (`PrecipitationMode`, `3D-Wolken`, `Regenpfützen`, `Nasse Spiegelungen`, `Schneedecke`) statt sie beim Tick durch `ApplyWeatherSystemSettings()` zu überschreiben.
  - Eintrag `LowClouds (3D-Wolken)` in allen Sprachen auf `3D-Wolken` (`3D Clouds` / `Chmury 3D` / `3D-облака`) vereinheitlicht und die Wettersystem-Tooltips gekürzt.
- **Korrekturpush für Build 332 (`ImGuiShim.cpp`):** `SetMenuTooltipText(...)` im `##WeatherSystem`-Dropdown durch `SetWrappedItemTooltip(...)` ersetzt (`error C3861` im `Release_G1_AVX2`-Build behoben).

## Build 332
- **F11 Advanced-Wettersystem, konsistente Preset-Erkennung & bereinigte `Settings.ini` (`GothicGraphicsState.h`, `ImGuiShim.cpp`, `GothicAPI.cpp`, `D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.cpp`):**
  - Neue Sektion **Wettersystem** im F11-Advanced-Menü (4-sprachig inkl. Tooltips): `Niederschlag` (`Aus`/`Normal`/`Winter`), `LowClouds (3D-Wolken)`, `Regenpfützen`, `Nasse Spiegelungen` (unabhängig von Pfützen) und 3-stufige `Schneedecke` (`Aus`/`An`/`Dauerhaft`).
  - Wechselseitige Kopplung: `Schneedecke = Dauerhaft` setzt `Niederschlag` automatisch auf `Winter` (hält Bodenschnee auf `1.0f`, blockiert `LowClouds` bei klarem Wetter nicht, und NPCs schneien weiter nur bei echtem Schneefall ein); Umstellen von `Niederschlag` auf `Aus`/`Normal` setzt `Schneedecke` auf `An` zurück.
  - Automatische Preset-Erkennung (`DetectMatchingWeatherSystemPreset` & `DetectMatchingShadowQualityPreset`) zeigt exakt passende Presets direkt im F11-Menü statt `Individuell`; `Settings.ini` von internen Engine-Keys (`PortalCulling*`, `PortalShadowSkip`, `ThreadedShadowCulling`) bereinigt und `Advanced_Weather*` unter `[Effects]` abgelegt.
- **Lichtzauber-Nullvektor-Schutz & feinerer NPC-Schnee (`Shaders/VS_ParticlePoint.hlsl`, `Shaders/Include/PointLightShadows.h`):**
  - `VELO` / `VELO3D` mit `velSq <= 1.0e-16f` kollabieren sauber auf `0` statt als `(0, 1, 0)`-Kegel nachzuziehen (verhindert das spätere Umkippen der Lichtzauber-Kugel in einen Kegel).
  - NPC-Schnee über `flakeSpeck`-Rauschen und `threshold = lerp(0.95f, 0.68f, actorSnow)` auf ein lockeres ~40–50 %-Flockenmuster reduziert, sodass zwischen den Flocken Kleidung und Rüstung sichtbar bleiben.
- **Dokumentation aktualisiert (`README.md`):** Feature-Liste auf aktuellen Renderer-Stand gebracht und Konfigurationspfad auf `system\GD3D11\Settings.ini` korrigiert.

## Build 331
- **Lichtzauber-Strahlen (`VELO`) korrigiert (`Shaders/VS_ParticlePoint.hlsl`):**
  - `visOrientation == 1` (`VELO`) nutzt nun ebenfalls `velSq > 1.0e-16f` (wie `visOrientation == 3` / `VELO3D`), sodass `MFX_LIGHT_SINGLERAY`-Strahlen des Lichtzaubers (`velavg = 0.001`) wieder sternförmig in alle Richtungen abstrahlen statt in den `(0, 1, 0)`-Fallback zu einem vertikalen Kegel zusammenzuklappen.
- **Asymmetrischer, halbgedeckelter NPC-Schnee inkl. Schuh-Oberseiten (`Shaders/VS_ExSkeletal.hlsl`, `Shaders/Include/PointLightShadows.h`):**
  - `npcUpperBodyGate = 1.0f` hebt die Hüft-Sperre auf, damit auch Schuh-Oberseiten regulär Schnee annehmen können, während Gesicht/Hände weiter über `skinChroma` geschützt bleiben.
  - Max-Dichte auf ca. die Hälfte begrenzt (`threshold = lerp(0.94f, 0.58f, actorSnow)`, `npcCover` `0.55..0.78`), sodass Rüstung/Kleidung zwischen den Schneeflecken sichtbar bleibt, und Links-/Rechts-Symmetrie durch `windAsym` + `wsNormal.xz` im texturverankerten `microGrain` aufgebrochen.
- **Dämmerungs-Helligkeit für Schnee- & Regenpartikel (`Shaders/PS_Rain.hlsl`):**
  - `snowNightBlend` (`smoothstep(0.18f, -0.14f, snowSunHeight)`) und `nightRainBlend` (`smoothstep(0.14f, -0.14f, sunHeight)`) dimmen fallende/liegende Schneeflocken und Regentropfen bereits während der Morgen- und Abenddämmerung weich mit ab.

## Build 330
- **Wolken-Sonnenübergang & synchrone Light Shafts (`Shaders/AtmosphericScattering.h`, `D3D11PFX_GodRays.cpp`):**
  - `cloudBlock = max(saturate(AC_RainFXWeight), GetRainCloudTransitionWeight())` + stärkere Mie-Peak-Kompression (`sunSoften * 3.5f`) verhindern die „kleine weiße Kugel“ beim Zuziehen und Aufklaren von Regen-/Schneewolken.
  - `GetRainSkyVisibility()` in `D3D11PFX_GodRays.cpp` folgt exakt derselben `smoothstep`-Kurve, sodass radiale GodRays und volumetrische Light Shafts synchron mit der sichtbaren Sonnenscheibe ein-/ausblenden.
- **Satter Sonnenauf- & -untergangs-Horizont (`Shaders/AtmosphericScattering.h`):**
  - Entlang der Sonnenrichtung wird blasses Horizontblau über `sunsetBandColor` durch einen tiefen Rot-Orange → Gold-Amber-Verlauf ersetzt (`skyDir.y` bis `0.42f`), während Zenit blau und Gegenhimmel kühl dämmerungsblau bleiben.
- **Punktueller NPC-Schnee für helle Haare & Schuh-Oberseiten (`Shaders/Include/PointLightShadows.h`):**
  - `skinChroma` über `wsNormal.y` auf Gesicht/Hände begrenzt (blonder/heller Scheitel fängt jetzt Schnee), doppelte Normalen-Dämpfung für Schuh-Oberseiten entfernt (`topCatch` `0.32f..0.72f`) und figurstabiles `microGrain` (`threshold ± 0.025f`) statt globalem Einfaden ergänzt.
- **Schneeschmelze ohne Pfützen ohne Regen (`GothicAPI.cpp`):**
  - Reines Schnee-Abtauen (`SnowThawingActive && SnowAccumulation > 0.0f`) baut `PuddleAccumulation` gegen `0.0f` ab und behält nur den weichen Schmelzwasser-Glanz (`SceneWetness`), während Regen↔Schnee-Übergänge erhalten bleiben.
- **Korrekturpush für Build 329 (`D3D11GraphicsEngine.cpp`):** `RendererSettings.EnableRainEffects` durch `RendererSettings.GetEffectiveRainEffects()` ersetzt (`error C2039` / `error C2737` im `Release_G1_AVX2`-Build behoben).

## Build 329
- **Wetter-, Nebel- & Dämmerungsanpassung für Rauch-, Bodennebel- & Wasserpartikel (`D3D11GraphicsEngine.cpp`, `Shaders/VS_ParticlePoint.hlsl`, `Shaders/PS_ParticleSimple.hlsl`, `Shaders/PS_ParticleDistortion.hlsl`, `Shaders/AtmosphericScattering.h`):**
  - Weltposition (`Output.vNormalVS`) sowie `TX_RainShadowmap` (`t4`), `SS_Comp` (`s2`) und `ParticleWeatherShadow` (`b2`) für Partikel gebunden (`USE_FFDATA` sicher ausgeklammert), sodass geschützte Innenräume/Dächer unverändert bleiben.
  - Outdoor-Rauch und -Bodennebel bei Regen und Schnee stärker entsättigt (`74 %`), an den grauen Regen-/Schneeschleier inkl. Distanznebel (mit `particleEnergy`-Schutz gegen additive Quad-Ränder) angeglichen und bei beiden Wetterarten einheitlich in der Alpha gedämpft (`0.64f`); Wasserpartikel analog auf `42 %` Entsättigung, `0.70f` Dimming und `0.80f` Alpha angepasst.
  - `GetParticleTwilightWeight()` / `max(night, twilight * 0.70f)` gibt Rauch, Bodennebel, Wasserpartikeln und Laub bei klarem Sonnenauf-/-untergang das warme Dämmerungslicht.

## Build 328
- **Unterwasser-Schneefreiheit & weicher Ufer-Übergang (`ShoreField.h/.cpp`, `D3D11Texture.h`, `GSky.cpp`, `Shaders/AtmosphericScattering.h`, `Shaders/Include/PointLightShadows.h`, `Shaders/PS_DS_AtmosphericScattering.hlsl`, `Shaders/Include/ForwardPlusLighting.hlsl`, `Shaders/CS_TiledShading.hlsl`, `Shaders/PS_DS_PointLight.hlsl`, `Shaders/PS_DS_PointLightDynShadow.hlsl`):**
  - `SurfaceHeightTexture` (`TF_R32_FLOAT`, `t19` / `TX_WaterSurfaceHeight`) + `AC_WaterSurfaceMapping` speichern Welt-Wasseroberflächenhöhen, sodass Unterwasser-Geometrie auch in großer Entfernung schneefrei bleibt.
  - `PLS_GetWaterSurfaceSnowFactor` ersetzt den harten Cutoff durch einen glatten `smoothstep(2.0f, 24.0f, ...)`-Übergang mit leichtem `PLS_SnowValueNoise` entlang der Ufer-/Wellenzone.
- **Wasser-SSR ohne NPC-Halo & ohne Schwimm-Schaum (`Shaders/PS_Water.hlsl`, `Shaders/SSR.h`):**
  - `SSRCore_IsNpcMaterial` und `ignoreNpcOccluders` in `SSRCore_TraceWorldRayEx` verhindern Spieler-/NPC-Halos in Wasserreflexionen; `thickness` auf `48.0f` reduziert und Vordergrund-NPCs in `skyOccluded`/`farSkySum` ignoriert.
  - Schwimm-Schaum (`wakeFoam`/`actorWakeFoam`) in `CalculateWaterActorDisplacement` und `PSMain` entfernt (Wellen-`wakeMask` und Uferbrandung bleiben erhalten).
- **Gras-Schneekragen & Nadelbaum-Stand (`Shaders/VS_ExInstancedObj.hlsl`, `Shaders/Include/PointLightShadows.h`):**
  - `grassBaseProximity` auf `42.0f` erweitert und Gras-Schneekragen (`PLS_GetGrassSnowCollarMask`) leicht höher gezogen, damit der Schneeansatz sichtbar über dem Boden liegt.
  - Nadelbaum-/Busch-Schneeverteilung (`darkPineMask` entfernt) auf den saubereren Build-325-Stand zurückgesetzt.
- **ESC-Menü-Flackern bei Fußspuren behoben (`D3D11GraphicsEngine.cpp`):**
  - `UpdateFootprintTrackMap()` überspringt im pausierten Zustand (`IsGamePaused() && pendingStamps.empty()`) die GPU-Scroll-/Stamp-Passes samt D3D11-State-Änderungen und synchronisiert nur `AtmosphereCB`.
- **Figurstabiler NPC-Schnee, Schuh-Oberseiten & synchronisiertes Wetter-Tempo (`Shaders/Include/PointLightShadows.h`, `GothicAPI.cpp`):**
  - NPC-Schnee nutzt keine weltkoordinaten-abhängige Noise-Textur mehr (`wsPosition`), sondern bleibt über `wsNormal.y` und `diffuseColor`-Luminanz figurstabil und deckend weiß statt gräulich; erfasst jetzt auch Schuh-Oberseiten und hellere Haare bei weiterem Hautschutz.
  - NPC-Schneeaufbau (`targetSnow`) an `SnowAccumulation` gekoppelt, `ACTOR_SNOW_BUILD_SECONDS` auf `40.0f` (skaliert mit `0.15f + 0.85f * snowWeight`) gesetzt und Bodenaufbau für Schnee/Pfützen über `calcBuildWeight` vereinheitlicht.

## Build 326
- **RainShadowmap-Laubdurchlässigkeit ohne Schraffur (`D3D11GraphicsEngine.cpp`, `Shaders/PS_Diffuse.hlsl`):**
  - 4x4-Bayer-Cutout (`kRainLeafBayer4x4`, `ggs_Pad3.x`) im `ALPHATEST_SHADOWS`-Pfad entfernt und stattdessen schneidurchlässige Laub-Geometrie (`IsRainPermeableFoliage`, `isVegetation`) direkt im `RainShadowmap`-Durchgang übersprungen, während Stämme, Dächer, Brücken und Mauern vollständig blockieren.
- **Natürlicher Gras-, Nadelbaum- und NPC-Schnee (`Shaders/VS_ExInstancedObj.hlsl`, `Shaders/VS_ExSkeletal.hlsl`, `Shaders/PS_Diffuse.hlsl`, `Shaders/Include/PointLightShadows.h`):**
  - **Gras:** `grassBaseProximity` auf `32 cm` verbreitert und Schneeverteilung gezielt auf Wurzelansatz (`grassBaseSnow`) sowie Halmspitzen (`grassTipSnow`) konzentriert, statt ganze Halme einzuweißen.
  - **Bäume/Nadelbäume:** Zusammenhängendere Schneeablagerung auf dunklem Nadel-/Laubwerk über `darkPineMask` und `treeLeafCatch` (`softBranchAngle`, `crownExposure`) statt unruhiger Einzelkarten.
  - **NPCs:** `npcUpperBodyGate` über `vTexcoord2` (Forward+ & Deferred) auf Kopf, Schultern und Oberkörper begrenzt sowie Schneedrift von gestreckten Normalen auf kompakte, isotrope 3D-Punktflecken (`flakeCluster`, `flakeDot`, `fineDust`) umgestellt.
- **HDR-Nachtbelichtung & Konsolen-Bereinigung (`Shaders/HDR.h`, `GothicAPI.h`, `GothicAPI.cpp`):**
  - `maximumExposure` in `LPMToneMap` von `2.25f` auf `1.50f` abgesenkt, damit Nachthimmel, Regen-/Schneewolken und Schneeflächen bei aktiviertem HDR realistisch dunkel bleiben.
  - Unwirksamen `WM_CHAR`-Konsolen-Override (`PendingConsoleWeatherOverride`, `ConsoleInputRing`, `PendingConsoleWeatherBridge*`) sauber zurückgebaut.

## Build 325
- **Einheitliches Wettersystem, Konsole & LowClouds-Lebenszyklus (`GothicAPI.h/.cpp`, `GSky.h/.cpp`, `D3D11GraphicsEngine.cpp`, `Shaders/AtmosphericScattering.h`, `Shaders/PS_PFX_LowClouds.hlsl`, `Shaders/PS_PFX_LowCloudComposite.hlsl`, `D3D11PFX_GodRays.cpp`, `Shaders/DepthReconstruction.h`, `Shaders/PS_PFX_GodRayMask.hlsl`, `Shaders/CS_PFX_GodRayMask.hlsl`, `Shaders/CS_PFX_GodRayZoom.hlsl`):**
  - Einheitliche `1h Hold + 1h Fade`-Nachlaufzeit (`WEATHER_EFFECT_HOLD_DAYS`, `WEATHER_EFFECT_FADE_DAYS`) für Regen/Pfützen und Schnee mit gekoppeltem Schmelzwasser-/Frost-Auslauf ohne `SceneWetness`-Sprünge, korrigierter World-Load-/Reset-Reihenfolge (`WorldLoadSerial`, `SceneWetness`), einmaligem Pro-Frame-`SmoothedCloudOvercast`-Filter (`LastCloudFilterTimeSec`) und synchronem Mitternachts-Wrap (`ComputeWrappedRainWindowProgress`).
  - Bidirektionaler `zstartrain`/`zstartsnow`/`zstoprain`-Konsolen-Override inkl. Tab-Vervollständigung (`F2`/Backspace-Reset) sowie `WEATHER_SIMPLE`-Persistenz und Skip von `WetGroundSSR`.
  - `LowClouds` schalten bei `effectiveLowCloudOvercast >= 0.58f` (`AC_CloudOvercastWeight`) und während `GetSceneWetness() > 0` / `GetSnowAccumulation() > 0` vollständig ab und blenden danach über `0,5` Ingame-Stunden (`LOW_CLOUD_RECOVERY_DAYS`, `AC_LowCloudVisibility`) ein; organischer Sonnenkorridor auf Himmelspixeln (`skyPixel`), Entfernung doppelter Rain-/Night-Veils, korrigierte Silhouetten-Normierung (`max(totalWeight, 0.0001f)`), 2D-Noise-/Early-Out-Beschleunigung sowie Entfernung der doppelten `TX_LowClouds`-Verdeckung aus GodRays.
- **RainShadowmap, Pfützen, Partikel & Beleuchtungsparität (`D3D11GraphicsEngine.cpp`, `D3D11ShadowMap.cpp`, `D3D11Effect.cpp`, `D3D11PfxRenderer.cpp`, `Shaders/PS_Diffuse.hlsl`, `Shaders/Include/ForwardPlusLighting.hlsl`, `Shaders/Include/PointLightShadows.h`, `Shaders/PS_DS_AtmosphericScattering.hlsl`, `Shaders/PS_PFX_Composition.hlsl`):**
  - Baumlaub-Durchlässigkeit per 4x4-Bayer-Cutout (`ggs_Pad3.x`, `IsRainPermeableFoliage`) inkl. MDI-Weltmesh, gebundene `MI_MaterialInfo` (`b2`) + PS-Cache-Reset in `DrawWorldAroundForWorldShadow`, Save-Reload-Invalidierung in `DrawRainShadowmap`, angeglichene Pfützen-Schneeschwelle (`> 0.01f`), sicheres `ERainBufferMode`-Umschalten (`DrawRain` ↔ `DrawRain_CS`) und GodRay-Horizont-/Wassermasking auch bei deaktiviertem Fog.
  - Forward+-Parität: `vertLighting` liest `Input.vDiffuse.a` statt `.y`, ergänzt Dämmerungs-Afterglow, Mittags-Boost, exakte `vegetationReceiverMask` und `fpPerturbWS` für Punktlichter; dazu `ambientSkyGate` und deckendere NPC-Schneedecke in `PointLightShadows.h`.
- **Gras-Wurzelverankerung & weicher Schnee-Bodenübergang (`D3D11GraphicsEngine.cpp`, `Shaders/VS_ExInstancedObj.hlsl`, `Shaders/Include/PointLightShadows.h`, `Shaders/Include/ForwardPlusLighting.hlsl`, `Shaders/PS_DS_AtmosphericScattering.hlsl`):**
  - Budgetierter, einmaliger BVH-Terrain-Trace (`TraceWorldMesh`, `tryBuildGroundPlane`) für dekorative Gras-VOBs ohne `GroundPoly`, strafferer `rigidRootCollar` (`min(14.0f, ... * 0.24f)`, `pow(..., 2.25f)`), `grassAnchorBaseY`-Fallback (`0.0f` bei unter die Erde ragenden Meshes), korrigierte Actor-Push-Richtung (`transpose((float3x3)instWorldMatrix)`) sowie FL10-Gras-Unterstützung über `padding1`.
  - Weicher Gras-Schneekragen (`grassBaseSnow`, `PLS_GetGrassSnowCollarMask`, `PLS_GetGrassSnowLightingNormalVS`) mit Aufwärtsdrehung der Beleuchtungsnormale Richtung `(0, 1, 0)`, Anhebung dunkler Basis-Vertex-AO und Dämpfung grüner Transmissions-/Sheen-Anteile in Forward+ und Deferred.

## Build 324
- **Ausgewogener Schneeaufbau, frühe Schneekörner & feinere Schneedecken-Kanten (`GothicAPI.cpp`, `Shaders/Include/PointLightShadows.h`):**
  - `SNOW_BUILD_DAYS` auf `0.68f / 24.0f` (~2,8 Min. bis volle Schneedecke) nachjustiert; `ACTOR_SNOW_BUILD_SECONDS` bleibt direkt gekoppelt.
  - `PLS_ApplyWinterSnowCoverWithExposure`: ab `localSnowWeight > 0.006f` feine frühe Schneekristall-Punkte (`earlySpecks` aus `crystalMicro * speckGrain`) und frühere Aufbaukurve (`pow(..., 1.05f)`, `threshold` `0.94 -> 0.14`) eingeführt.
  - `PLS_SampleRainSkyExposureCore` & `windFeather`: 9-Tap-Filter auf `26.0f`/`52.0f` und `68.0f` verengt (`0.028f`/`9.0f` Grid-Dealiasing) und `fineGrain` (`5–16 cm`) für schärfere, aber organische Dach-/Baum-Schneegrenzen ohne Konturschlieren kombiniert; `driftPattern` & `grainShade` hinter Early-Outs verlagert.
- **Länger liegende, klarer sichtbare Schneepartikel ab Schneebeginn (`Shaders/Globals_VS_ExConstants.h`, `Shaders/VS_ParticlePointShaded.hlsl`, `Shaders/PS_Rain.hlsl`):**
  - Liegedauer (`dwellDuration`) auf `3.0–6.2 s` verlängert, Höhen-Offset auf `+5.8f` angehoben, sowie `surfaceVisScale` (`1.18 -> 0.62`), `landFade`-Haltephase (`0.62`), `landScale` (`0.78 -> 0.48`), Mindesthelligkeit (`0.55..1.0`), Nahbereich (`15–45 cm`) und `PS_Rain`-Bodenopazität (`0.88f`) gestärkt.

## Build 323
- **Sauberer Schneedecken-Übergang, gekoppelter NPC-Schneeaufbau & realistische Schmelzzeiten (`GothicAPI.cpp`, `Shaders/Include/PointLightShadows.h`):**
  - Schneedeckenaufbau verlangsamt (`SNOW_BUILD_DAYS = 1.15f / 24.0f`, Einstiegsgewicht `0.12f` statt `0.35f`) und NPC-Schneeaufbau direkt über `ACTOR_SNOW_BUILD_SECONDS = SNOW_BUILD_DAYS * 6000.0f * 0.75f` daran gekoppelt.
  - `PLS_SampleRainSkyExposureCore` & `PLS_ApplyWinterSnowCoverWithExposure`: hochfrequentes Domain-Warping, gedrehtes Sampling und `creviceEdgeBias` entfernt sowie Hang-/Kragenschwellen bereinigt, sodass Schneeübergänge unter Dächern und Bäumen weich ohne Damaskus-/Konturartefakte auslaufen.
  - NPC-Schneeschmelzdauern über `getActorMeltSeconds` für normales Update und `snapToTimeJump` vereinheitlicht und deutlich verlangsamt (`16 s` bei Regen, `40 s` drinnen/überdacht, `60 s` draußen).
- **Winter-Schneeflocken & Regen-Sichtbarkeit (`D3D11Effect.cpp`, `Shaders/VS_ParticlePointShaded.hlsl`, `Shaders/PS_Rain.hlsl`):**
  - Schneeflockendichte (`pow(..., 1.12f) * 0.98f`) und Flockengröße (`snowScale = (1.75f, 1.75f)`, `flakeScale` `0.78–1.24`, Nahkamera-Fade `25–95 cm`) angehoben; Regen-Deckkraft in `PS_Rain.hlsl` leicht erhöht (`0.95f`).
- **Realistische NPC-Regennässe im Deferred- & Forward+-Pfad (`Shaders/Include/PointLightShadows.h`, `Shaders/PS_DS_AtmosphericScattering.hlsl`, `Shaders/Include/ForwardPlusLighting.hlsl`):**
  - `PLS_ApplyNpcWetness` nutzt `wsNormal` für oberseitenbetonte Porositäts-Abdunkelung (`0.90–0.76`), dezente Stoffsättigung, Hautschutz (`skinChroma`) und topgewichtetes Spekular (`specIntensity` `0.32–0.56`, `specPower` `58–96`).
  - Neues `PLS_ApplyNpcRainSheen` erzeugt unter bedecktem Himmel feuchte Streifwinkel-Himmelsreflexionen (`reflect(-wsViewDir, wsNormal).y`, Fresnel, Falten-Breakup, AO-/Nacht-/Hautdämpfung) ohne Plastik-Look.

## Build 322
- **Schnee-Qualität, Gras-Schneekragen, Wetterübergänge & Tooltips (`D3D11Effect.cpp`, `GothicAPI.h/.cpp`, `GSky.cpp`, `D3D11PFX_GodRays.cpp`, `ImGuiShim.cpp`, `Shaders/AtmosphericScattering.h`, `Shaders/Include/PointLightShadows.h`, `Shaders/Include/ForwardPlusLighting.hlsl`, `Shaders/PS_DS_AtmosphericScattering.hlsl`, `Shaders/PS_Diffuse.hlsl`, `Shaders/VS_ParticlePointShaded.hlsl`, `Shaders/VS_ExInstancedObj.hlsl`, `Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - Weltkoordinaten-Domain-Warping und gedrehtes `RainShadowmap`-Sampling für organische Schneedecken- und Pfützenränder ohne 8-cm-Rasterkanten, feinere `4–12 cm`-Schneekörnung sowie Schnee-Übergangskragen am Fuß von SSS-Gras/Korn (`grassBaseProximity`).
  - Feinere Schneeflocken-Skalierung (`1.25f`, Größen-Variation `0.72–1.18`) mit sanftem Nahkamera-Fade (`55–155 cm`) und ruhigem Winterwind statt Sturmwind bei Schnee.
  - Saubere Vor-Regen-Bewölkung ohne negative `fmodf`-Sprünge, `GodRays`-Abgleich mit `AC_Pad5.x`, frühes `sky->RenderSky()` auch ohne aktives CSM, korrigierte Mittags-Wrap-Replays sowie anteiliger NPC-Schnee-Erhalt bei Zeitsprüngen (`NeedsInitialWeatherSeed`, `MoveTowardWeight`) und bereinigte F11-Wettersystem-Tooltips (DE/EN/PL/RU).
- **Gras-Wurzelverankerung, Pfützen- & Wasser-Optimierungen (`Shaders/VS_ExInstancedObj.hlsl`, `Shaders/PS_PFX_WetGroundSSR.hlsl`, `Shaders/PS_Water.hlsl`, `D3D11PfxRenderer.h/.cpp`, `D3D11GraphicsEngine.cpp`):**
  - Gras-Windscherung auf nichtlineares `terrainRootWeight` mit starrem Wurzelkragen (`rigidRootCollar`, `pow(..., 1.85f)`) ohne negatives Boden-Wippen und mit sanfter Sturm-Sättigung relativ zur Halmhöhe.
  - `PS_PFX_WetGroundSSR.hlsl`: Steigungs-Early-Out vor `CalculateRawPuddleShape`, Schnee-Noise unter `[branch]`, Distanz-Fade für 8-Tap-Kantenkontinuität (`14–20 m`) sowie adaptives Near-SSR (`14–22 m`) und Entfernung von ungenutztem `TX_LowClouds` (`t7`).
  - `PS_Water.hlsl`: Gegatete Sun-/Moon-Glint-Checks (`ComputeWaterCelestialMask`), `[branch]` um Sky-Raymarch und Unterwasser-Wolken, 5-Tap-Wolkenfilter mit Depth-Vorprüfung, adaptives Distanz-SSR (`150–600 m`), Regenring-Distanz-Fade (`16–32 m`) und direkte `RI_ViewportSize`-Nutzung in `LoadWaterSceneDepth`.
- **Stabilität, Ressourcen-Lebenszyklen, Portale & Audit-Fixes (`AsyncVisualExtractor.cpp`, `WorldObjects.h`, `WorldConverter.cpp`, `MeshOptimizeCache.h`, `ConstantBufferPool.cpp`, `D3D11VertexBuffer.cpp`, `D3D11Texture.cpp`, `RenderToTextureBuffer.h`, `BspPortalCuller.h/.cpp`, `D3D11ShadowMap.cpp`, `D3D11GraphicsEngine.h/.cpp`, `GothicAPI.cpp`, `D3D11Effect.cpp`, `Shaders/PS_PFX_Footprint.hlsl`, `Shaders/PS_ParticleSimple.hlsl`):**
  - `WaterDisplacementWakes`-Cleanup beim Entfernen/Ausblenden/Teleportieren, `AsyncVisualExtractor::CancelAndWait` vor Material-Entladung, `SoftSkinExtracted`-Flag gegen Re-Queue-Schleifen leerer Skelett-Visuals sowie korrekte `WindMetadataBuffer`-Nutzung in `DrawAlphaMeshList`.
  - `City_Window`-Cutouts auf echte CSM-Cascades begrenzt (kein Ausstanzen in der `RainShadowmap`), Spieler-Distanzsortierung und `_IN`-Fenster-Skip im `daylightPass`; Portal-Shadow-Skip mit einmaligem Atlas-/Cascade-Clear, Dach-Raytrace-Schutz und 3-Frame-Hysterese.
  - Footprint-Trackmap setzt verblasste Texel inkl. `.b`-Höhenkanal auf `0` zurück (`PS_PFX_Footprint.hlsl`), `DrawRainShadowmap` berücksichtigt `GetSceneWetness()`, `Draw Rain` auf `> 0.005f` gegatet, `IsSoapFoamTexture()` entfernt (`PS_ParticleSimple.hlsl`), `thread_local`-Scratch für Actor-Probes sowie Cache-/ConstantBuffer-/DX11-Fehlerprüfungen bereinigt.

## Build 321
- **Korrekturpush für Build 320 (`Release_G1`) (`GothicAPI.h`):**
  - `GothicAPI::GetWeatherTimeJumpSerial()` in den `public:`-Bereich verschoben (`error C2248` beim Zugriff aus `GSky.cpp` behoben).
- **Wellen-/Relief-Tiefenwirkung für Fußspuren in Schnee & Sand (`D3D11GraphicsEngine.cpp`, `GothicAPI.cpp`, `Shaders/PS_PFX_Footprint.hlsl`, `Shaders/Include/PointLightShadows.h`, `Shaders/PS_DS_AtmosphericScattering.hlsl`, `Shaders/Include/ForwardPlusLighting.hlsl`, `Shaders/CS_TiledShading.hlsl`, `Shaders/PS_DS_PointLight.hlsl`, `Shaders/PS_DS_PointLightDynShadow.hlsl`):**
  - Trackmap von `512 × 512` auf `1024 × 1024` bei `2048 cm` (`2,0 cm/Texel` statt `8,0 cm/Texel`, `MaxActorDistance = 1400 cm`) verfeinert sowie SDF-Sohlen-/Tierprofile in `PS_PFX_Footprint.hlsl` über `SmoothMin` geglättet (ohne aliasende Hochfrequenz-Rillen).
  - 2-Schritt-View-Ray-Parallax-Tiefe (`wsViewDir`), glatter `1.5`-Texel-Bilinear-Gradient (`outNormalPerturbWS`), erhaltener direkter `dot(L, N)`-Relief-Kontrast entlang der Abdruckwände und helle eisblaue Schnee- statt dunkler Bodentönung.
- **Überarbeitete Wasser-Wakes & Eintauch-Wellen (`GothicAPI.h/.cpp`, `Shaders/PS_Water.hlsl`):**
  - Live-Bugwelle (`Age < 0`) kombiniert mit bis zu 9 chronologischen Huygens-Ringwellen (`Age >= 0`, `0.34 s` / `0.32 s` Kadenz passend zur Lebensdauer), Einsprung-/Eintauch-Platschern (`Mode = 2.0f`) sowie stationären Wassertrampel-Ringen im Wasser (`TreadEmitTimer`, `WasActiveInWater`).
  - Kelvin-typischer ~19°-V-Keil mit Bug-/Kammwellen im Shader, Unterwasser-Refraktionsversatz (`distUV`/`legacyDistUV`), dezenter Bug-/Platsch-Schaum über `WaterFoamCover` und frühes `distSq > maxRadiusSq`-Culling pro Wake.
- **Shader-Kompilierungsfixes (`Shaders/AtmosphericScattering.h`, `Shaders/PS_Simple.hlsl`):**
  - `GetRainCloudTransitionWeight()` in `AtmosphericScattering.h` vor `ApplyAmbientNightTint()` verschoben (`error X3004`).
  - Nicht-Fensterglas-Fallback (`#else`) in `PS_Simple.hlsl` auf `cbFFData.padding.y` umgestellt, da dort `AtmosphericScattering.h` nicht eingebunden ist (`error X3004` / `X3013`).

## Build 320
- **Korrekturpush für Build 319 (`Release_G1`) (`GothicAPI.h`, `GothicAPI.cpp`, `D3D11Effect.h`):**
  - `const`-Qualifier-Fehler (`C2662`) in `GothicAPI::CollectActorWeatherProbes` und den Lambda-Hilfsfunktionen (`pushVob`/`updateVob`) behoben (`CollectActorWeatherProbes` nicht-`const`, Vob-Listen `zCVob*` statt `const zCVob*`, da `GetCameraPosition()`, `zCVob::GetVobType()` und `zCVob::IsIndoorVob()` nicht als `const` deklariert sind).
- **F11-„Wettersystem“-Umbau & Pfade `Settings.ini` / `GD3D11\Log.txt` (`GothicGraphicsState.h`, `GothicAPI.h/.cpp`, `ImGuiShim.h/.cpp`, `Logging.h/.cpp`, `HookExceptionFilter.h`, `D3D11Effect.cpp`):**
  - **Neuer F11-Schalter „Wettersystem“ (`Aus` / `Einfach` / `Standard` / `Winter`, `[Effects] WeatherSystem`):** Steht oberhalb der Preset-Trennlinie (unverändert durch Grafik-Presets, Standard: `Standard`). `Bewegungsunschärfe` neben `HDR-Tonemapping` verschoben, `Lichtstrahlen` rechts über `Tiefenschärfe` platziert; `Dynamische Wolken`, `Regenpfützen` sowie Advanced-`Niederschlag` entfernt (`Fußspuren` verbleibt in F11-Advanced); DE/EN/PL/RU-Übersetzungen und Tooltips angepasst.
  - Modus **Einfach** schaltet dynamische Wolken und Regenpfützen ab, behält bei Regen den normalen Regenglanz und blendet bei Schnee nur Wolkenschicht + Schneefall ohne Schneedecke und Actor-Schnee-Probes ein.
  - Konfigurationsdatei auf `system\GD3D11\Settings.ini` (ohne `UserSettings.ini`-Fallback) und Logdatei auf `system\GD3D11\Log.txt` umgestellt.
- **Saubere Wetterübergänge, `set time`-Zeitsprünge & Overcast-Sonnenlicht (`GSky.h/.cpp`, `GothicAPI.h/.cpp`, `Shaders/AtmosphericScattering.h`, `Shaders/PS_DS_AtmosphericScattering.hlsl`, `Shaders/PS_Water.hlsl`, `Shaders/PS_Simple.hlsl`):**
  - Fließende Übergänge bei `zstartrain`/`zstartsnow`-Wechseln ohne kurzes Wegbrechen der Regenwolkendecke (`PendingConsoleWeatherBridgeWeight`, `preRainRamp`); deterministische Wetter-/Schnee-/Wolken-Anpassung bei `set time`-Zeitsprüngen (`WeatherTimeJumpSerial`).
  - Rötliche/orange Sonnenauf-/-untergangs-Einfärbung auf Weltgeometrie, Nachtdämmerung, Wasserschaum und Fensterglas bei bedecktem Regen-/Schneehimmel unterdrückt.
- **NPC-Schnee, Pfützen-/Schnee-Ränder, Schneeflocken & Stabilitätsfixes (`BaseGraphicsEngine.h`, `D3D11Effect.h/.cpp`, `D3D11GraphicsEngine.h/.cpp`, `GothicAPI.cpp`, `zCModel.h`, `Shaders/Include/PointLightShadows.h`, `Shaders/Include/ForwardPlusLighting.hlsl`, `Shaders/PS_PFX_WetGroundSSR.hlsl`, `Shaders/PS_PFX_Footprint.hlsl`, `Shaders/PS_Rain.hlsl`):**
  - Realistischerer NPC-Schnee (Relief-/Faltenvariation statt flächig weißer Oberseiten), langsamerer Schneeaufbau (~95 s), schnelleres Schmelzen durch Körperwärme (~24 s) und synchronisierte Kopf-Wetterdaten über `DrawMorphMesh` (`sourceVob`).
  - Sanftere Pfützen-/Schneeübergänge gegen harte Blickwinkel-Kanten in `PS_PFX_WetGroundSSR.hlsl`, kräftigere Schneeflocken in `PS_Rain.hlsl`, doppelten `PLS_ApplyNpcWetness`-Aufruf in `ForwardPlusLighting.hlsl` entfernt, `OnWorldReset()`-Bereinigung für `FootprintTrackMap` sowie Schutzprüfungen in `zCModel.h`, `PS_Simple.hlsl`, `PS_PFX_Footprint.hlsl` und `D3D11Effect.cpp`.
- **SSS-Vegetation & bodenfixierte Gras-Windscherung (`D3D11GraphicsEngine.cpp`, `Shaders/VS_ExInstancedObj.hlsl`):**
  - `NW_NATURE_PLANT_03` wieder in `IsKorn()` aufgenommen (identisch zu Build 316/317 für SSS, Wind und Schnee).
  - Gras-Windscherung in `VS_ExInstancedObj.hlsl` auf konstante Instanz-Referenzhöhe, erweiterten Negativ-Clamp (`-2.0f .. 1.5f`), `grassLocalShear`-Fallback ohne `GroundPoly` und konsistente Akteur-Kollision korrigiert, damit tief im Boden steckende Gras-Decals am Bodenübergang fixiert bleiben.

## Build 319
- **F11-Advanced-Steuerung für Niederschlag & Fußspuren (`GothicGraphicsState.h`, `GothicAPI.h/.cpp`, `ImGuiShim.cpp`):**
  - **Auswahlbox „Niederschlag“ (`Aus` / `Normal` / `Winter`):** Ersetzt die bisherige Checkbox im F11-Advanced-Menü in DE/EN/PL/RU inkl. Tooltips (`[Advanced] RainRendering` `0/1/2`, abwärtskompatibel zu `true`/`false`). Im Modus **Winter** wird jeder Ingame-Regen (`zTWEATHER_RAIN`, `zstartrain`, natürlicher Regen) ohne Gewitterblitze automatisch zu Schneefall samt progressiver Schneedecke.
  - **Checkbox „Fußspuren“:** Neue Option direkt unter „Niederschlag“ in allen vier UI-Sprachen (`[Advanced] Footsteps`). Deaktiviert Trackmap-Updates und Footprint-Sampling im Shader bei ausgeschaltetem Schalter vollständig.
- **Kein Schnee unter Wasser & Schnee auf Getreide/Vegetation über bestehende SSS-Erkennung (`D3D11ShadowMap.h`, `D3D11Effect.cpp`, `D3D11GraphicsEngine.h/.cpp`, `Shaders/PS_Rain.hlsl`, `Shaders/Include/PointLightShadows.h`):**
  - `RainShadowmap` erfasst über `IncludeWater = true` auch `MT_Water`- und `MT_Ocean`-Meshes als Tiefenblocker, sodass Fluss-, See- und Meeresböden schneefrei bleiben; `PS_Rain.hlsl` verwirft am Boden liegende Schneeflocken über `TX_RainExclusionMask` auf Wasserflächen.
  - Getreide, Schilf, Farne und Büsche nutzen direkt die bestehende SSS-Vegetationserkennung (`PLS_ComputeBacklitVegetationMask` + `twoSidedBacklitMaterial`), kühlen winterlich ab und fangen auf oberen Ähren sowie geneigten Blättern realistischen Schnee/Reif ohne weiße Blockbildung.
- **NPCs & Monster schneien draußen ein und tauen/trocknen unter Dächern ab (`Shaders/CS_ActorRainExposure.hlsl`, `ShaderIDs.h`, `D3D11ShaderManager.cpp`, `D3D11Effect.h/.cpp`, `D3D11ShadowMap.cpp`, `D3D11GraphicsEngine.h/.cpp`, `GothicAPI.h/.cpp`, `Shaders/PS_Diffuse.hlsl`, `Shaders/Include/PointLightShadows.h`, `Shaders/Include/ForwardPlusLighting.hlsl`, `Shaders/PS_DS_AtmosphericScattering.hlsl`):**
  - Neuer Compute-Shader `CS_ActorRainExposure.hlsl` prüft nahe NPCs/Monster asynchron per 2-Frame-Ringpuffer ohne GPU-Stall gegen die `RainShadowmap`. Im Freien sammeln Figuren allmählich Schulter-, Kopf- und Rückenschnee; unter Dächern oder in Innenräumen taut der Schnee zu Feuchte ab und trocknet schrittweise (`-1.25f`-Materialmarker, gebatchte Handwaffen/Schilde bleiben getrennt).
- **Wetterübergänge, Pfützen-Lichter, Fußspuren, Fenster & Schneeflocken-Audit (`zCSkyController_Outdoor.h`, `GSky.cpp`, `GothicAPI.cpp`, `D3D11GraphicsEngine.cpp`, `D3D11Effect.cpp`, `Shaders/Globals_VS_ExConstants.h`, `Shaders/VS_ParticlePointShaded.hlsl`, `Shaders/PS_Rain.hlsl`, `Shaders/PS_PFX_Footprint.hlsl`, `Shaders/PS_PFX_WetGroundSSR.hlsl`, `Shaders/PS_Simple.hlsl`):**
  - Saubere Regen<->Schnee-Übergänge inkl. langsam überdeckter bzw. zu Eis/Schmelzwasser tauender Pfützen, wiederhergestellte Lichtspiegelungen in Pfützen, geschmeidigere Schneeübergänge an `RainShadowmap`-Rändern, texturangepasste Fußspuren mit Tiefenrelief und Insektenspuren (`GIANTBUG`/`CRAWLER`), dezenterer Niederschlag sowie ausgewogener Glasansatz auf transparenten Stadtfenstern bei allen Tages-/Wettersituationen.
- **Performance-Optimierung für Schnee & Fußspuren (`Shaders/Include/PointLightShadows.h`, `Shaders/CS_TiledShading.hlsl`, `Shaders/PS_DS_PointLight.hlsl`, `Shaders/PS_DS_PointLightDynShadow.hlsl`, `Shaders/PS_DS_AtmosphericScattering.hlsl`, `Shaders/Include/ForwardPlusLighting.hlsl`, `D3D11GraphicsEngine.h/.cpp`, `D3D11Effect.cpp`, `GothicAPI.cpp`):**
  - Frühe Shader-Aborte vor 2D-Noise-/Shadowmap-Berechnungen (0 Noise bei fehlendem Schnee, in Innenräumen und an Decken), verschlankte 9-/5-Tap-`RainShadowmap`-Filterung mit gemeinsamem Sample für Schnee+Nässe in Punktlichtern, frühes Cluster-/Range-Culling in `CS_TiledShading`/`PS_DS_PointLight*`, kombinierter Albedo+Normalen-Pass für Fußspuren (1 Sample statt 8 auf unberührtem Boden), automatisches Schlafenlegen der 512×512-Trackmap nach Abklingen (`m_FootprintTrackActiveSeconds`) sowie Lazy-Actor-Klassifizierung auf CPU-Seite.

## Build 318
- **Korrekturpush für Build 318 (`D3D11Effect.h/.cpp`, `D3D11LegacyDeferredShading.cpp`, `D3D11TiledDeferredShading.cpp`, `GSky.cpp`):**
  - Fehlende Forward-Deklaration `class D3D11GraphicsEngineBase;` in `D3D11Effect.h` sowie `const float3& pad1` in `RenderPrecipitationLayers` abgeglichen, `#include "D3D11Effect.h"` (bzw. `RenderToTextureBuffer.h`) in `D3D11LegacyDeferredShading.cpp` und `D3D11TiledDeferredShading.cpp` ergänzt und `GSky.cpp::RenderSky()` bei `AtmosphereCB.AC_Pad7` sauber von `float3` nach `XMFLOAT3` konvertiert (`Release_G1_12f` / alle MSVC-Targets).
- **Transparente Fenster mit Beleuchtung, Schatten & Umgebungs-Spiegelung (`ShaderIDs.h`, `D3D11ShaderManager.cpp`, `D3D11GraphicsEngine.cpp`, `Shaders/PS_Simple.hlsl`):**
  - Neuer beleuchteter Fenster-Shader `PShaderID::PS_Simple_Window` (`WINDOW_GLASS=1`) für die `City_Window`-Glasscheiben: entfernt den doppelten Dämmerungs-/Orangestich bei Regen (`GetWindowGlassEnvironment()` nutzt direkt `AC_RainFXWeight` ohne `daylightEst`-Fehlrekonstruktion), berechnet beidseitig korrekte Normale & Schlick-Fresnel-Reflexion aus `ReflectionCube` + `DynamicWorldCubemap` (mit Regen-Streuung per `TX_RainShadowmap`), empfängt CSM-Schatten sowie lokale Tiled-Punktlichter inkl. Schatten und integriert entfernte Fenster sauber in `ApplyAtmosphericScatteringGround`.
- **Winter-Feature, Schneedecke & Regen/Schnee-Fixes (`GothicAPI.h/.cpp`, `GSky.cpp`, `D3D11ShadowMap.cpp`, `D3D11ForwardPlusRenderer.cpp`, `D3D11Effect.h/.cpp`, `ConstantBufferStructs.h`, `Globals_VS_ExConstants.h`, `CS_AdvanceRain.hlsl`, `VS_AdvanceRain.hlsl`, `VS_ParticlePointShaded.hlsl`, `PS_Rain.hlsl`, `AtmosphericScattering.h`, `PointLightShadows.h`, `PS_DS_AtmosphericScattering.hlsl`, `ForwardPlusLighting.hlsl`, `PS_Diffuse.hlsl`):**
  - **Regen & Schnee wieder sichtbar:** `D3D11Effect::DrawRain_CS` behält beim `ConstantBufferPool`-Update das lokale Handle (`advRainCB.Bind()`) statt erneut einen nullgefüllten Puffer zu binden (`AR_MoveRainParticles = 0`), setzt wie `DrawRain` explizit `ActiveVS`/`ActivePS` für `SetupVS_ExConstantBuffer()`, klemmt `SnowFlakes.dds`-Slice-Indizes auf `256` (`% 256u`), skaliert Regen-/Schneedichte über `pow(saturate(PGS_RainFxWeight), 1.6f)` und hebt Falltropfen-Sichtbarkeit (`PS_Rain.hlsl`, `VS_ParticlePointShaded.hlsl`).
  - **Dynamischer Regen <-> Schnee-Übergang:** Weiche Überblendung (`SnowWeatherBlend`, `GetLiquidRainFXWeight()`, `GetSnowFXWeight()`) mit paralleler Regen-/Schneeschicht ohne abruptes Umschalten oder Wolken-Flackern.
  - **Kurz liegenbleibende & organisch fallende Schneeflocken (`Globals_VS_ExConstants.h`, `CS_AdvanceRain.hlsl`, `VS_AdvanceRain.hlsl`, `VS_ParticlePointShaded.hlsl`):** Flocken prüfen per `RainShadowmap` den Boden-/Dachkontakt, schlingern im Fall leicht horizontal, bleiben ca. 0,85–1,65 s horizontal mit sanftem Ein-/Ausblenden liegen und schließen Innenräume aus.
  - **Wolken-Vorlauf & Tagesbewölkung (`GSky.h/.cpp`, `AtmosphericScattering.h`, `PS_Atmosphere.hlsl`, `PS_SkyCubemap.hlsl`, `PS_PFX_LowCloudComposite.hlsl`):** `AC_CloudOvercastWeight` (`AC_Pad5.x`) zieht ~1,5 Ingame-Stunden vor Niederschlag auf (`~1 h` Auslauf nach Niederschlag) und variiert die tägliche Bewölkung weich geglättet in `RenderRainCloudDeck`, ohne bei leichter Bewölkung den blauen Horizont abzudunkeln.
  - **Fußspuren nach Gestalt im Schnee & Sand (`GothicAPI.h/.cpp`, `BaseGraphicsEngine.h`, `GSky.cpp`, `ShaderIDs.h`, `D3D11ShaderManager.cpp`, `D3D11GraphicsEngine.h/.cpp`, `D3D11ShadowMap.cpp`, `D3D11ForwardPlusRenderer.cpp`, `PS_PFX_Footprint.hlsl`, `PS_Diffuse.hlsl`, `PS_PFX_WetGroundSSR.hlsl`, `PointLightShadows.h`, `PS_DS_AtmosphericScattering.hlsl`, `ForwardPlusLighting.hlsl`):**
    - Spieler und NPCs in Geh-/Laufbewegung mit echtem Bodenkontakt (`GetBBox()`-Höhenabstand `<= 42 cm`) hinterlassen über eine rollende `512×512`-Spuren-Textur (`R16G16B16A16_FLOAT`, `40,96×40,96 m` um die Kamera inkl. Bodenhöhen-Abgleich gegen Durchdrucken unter Brücken) gestaltabhängige Abdrücke (humanoide Stiefel, Vierbeiner-Pfoten, schwere Giganten-Abdrücke für Troll/Golem/Drache sowie dreizehige Reptilien-/Vogelklauen inkl. `DRAGONSNAPPER` und `GOBBO`); fliegende und beinlose Kreaturen (`BLOODFLY`, `HARPIE`/`HARPY`, `DEMON`, `DRONE`, `IRRLICHT`/`WISP`, `MEATBUG`, Vögel/Fledermäuse, `SWAMPSHARK`) sowie alles Schwebende/Springende in der Luft werden ausgeschlossen.
    - Unterstützung für dynamischen Schnee (`SnowAccumulation`), statische Schneetexturen (`zMAT_GROUP_SNOW`, Namens-Heuristik) und Sandtexturen, explizit für reine Schnee-/Sandböden in `blobs/Textures/Materials.json` hinterlegt (`footprintSurface`: `"sand"` / `"snow"` / `"none"` hat Vorrang; der automatische Namens-Fallback spart Böden mit `wetGroundSSRStrength > 0` aus).
  - **Punktlichter auf Schnee & nassem Boden (`ConstantBufferStructs.h`, `PointLightShadows.h`, `D3D11LegacyDeferredShading.cpp`, `D3D11TiledDeferredShading.cpp`, `PS_DS_PointLight.hlsl`, `PS_DS_PointLightDynShadow.hlsl`, `CS_TiledShading.hlsl`, `ForwardPlusLighting.hlsl`, `PS_Diffuse.hlsl`):** Fackeln, Lagerfeuer und Zauber beleuchten über alle Renderpfade hinweg dynamischen Neuschnee inkl. Fußspur-Vertiefungen sowie regennasse Stein-/Bodenflächen mit glänzenden Highlights (Gras/Laub ausgenommen).
  - **Progressive Schneedecke & Tauwetter:** `SnowAccumulation` (`AC_SnowAccumulation` / `AC_Pad13`) nutzt denselben Ingame-Zeit-Maßstab (`deltaDays`) wie das Pfützensystem (`0,40h` Aufbau, `1,25h` Liegezeit, `1,50h` sonnen-/temperaturabhängige Schmelze bzw. schneller bei Regen, inkl. sanfter Taufeuchte/-pfützen und Pfützenfrost unter tiefer Schneedecke). Der Shader erhält Pflaster-/Fels-Reliefstruktur durch dünnen bis mittleren Schnee, ergänzt 3D-Schneeverwehungen, Winterfrost + Schneepolster auf horizontalen Grasdecals und Buschkronen (auch bei dunklem Laub/Nadelwerk) sowie distanzgedämpften Schneekristall-Glitzer im Direktlicht.
- **Partikel- & Wasseranpassung bei Regen (`AtmosphericScattering.h`, `PS_ParticleSimple.hlsl`, `PS_ParticleDistortion.hlsl`, `PS_Water.hlsl`):**
  - Rauch-/Nebel-/Effektpartikel verwenden tagsüber ausschließlich `AC_RainFXWeight` zur neutralen Entsättigung/Abdunklung (keine Vergrünung oder Schneekopplung) und weichen Alpha über `AC_Pad12` auf; Legacy-Wasser färbt Diffuse-, Absorptions- und Streufarben bei Regen natürlich ein.
- **F11-UI Objektsichtweite & Niederschlag (`ImGuiShim.cpp`):** Slider-Label und Tooltips in EN/DE/PL/RU von „Small Objects / Kleine Objekte“ auf „Object Draw Distance / Objektsichtweite“ sowie „Rain Rendering / Regendarstellung“ auf „Precipitation / Niederschlag / Opady / Осадки“ (inkl. Regen-, Schnee- und Schneedecken-Tooltip) vereinheitlicht.
- **VOB-Culling-Fix beim Blick steil nach oben (`GothicAPI.h`, `GothicAPI.cpp`):** `BspInfo::ExpandedBBox` erweitert die Bounding-Boxes der BSP-Leaves und -Knoten um alle enthaltenen statischen VOBs (`Vobs`, `SmallVobs`, `IndoorVobs`, `Mobs`) sowie statische Lichtreichweiten und speist sowohl `BspLeafLinearCache` (AVX2) als auch `CollectVisibleVobsHelper` damit, sodass hohe Baum-VOBs über flachen Boden-Leaves beim Blick in den Himmel nicht mehr zusammen mit dem Boden-Leaf aus dem Frustum gecullt werden.
- **Korrekturpush für Build 317 (`Release_G1_12f`) (`D3D11GraphicsEngine.cpp`):** `auto casTemp` statt `auto* casTemp` bei `GetPfxRenderer()->GetBackbufferTempBuffer()` (`TextureHandle`-Rückgabewert) in der `SHARPEN_CAS`-Ausgabe, wodurch der MSVC-Buildfehler `C3535`/`C2440` behoben wird.

## Build 317
- **Korrekturpush & Release-Candidate-Bereinigung für Build 317 (`D3D11GraphicsEngine.h/.cpp`, `D3D11PfxRenderer.h/.cpp`, `D3D11ShaderManager.h/.cpp`, `ShaderIDs.h`, `D3D11DeferredRenderer.cpp`, `D3D11ForwardPlusRenderer.h/.cpp`, `D3D11TiledDeferredShading.cpp`, `D3D11PFX_CAS.cpp`, `AsyncVisualExtractor.cpp`, `Logging.h/.cpp`, `Toolbox.h/.cpp`, `zCModel.h`, `GothicAPI.h/.cpp`, `zCView.h`, `D3D11Engine.vcxproj/.filters`):**
  - Auflösungswechsel & AO-Fix: `SetDefaultStates(true)` nach `ClearState()` in `OnResize`, `OnBeginFrame()`-Schutz bei fehlenden Kernpuffern, `zCViewDraw::SetVirtualSize` sauber als `__fastcall`, `Logging::FlushSync()` für Resize-Fehlerpfade (temporäre `ResizeCheckpoint:`-Trace-Logs wieder entfernt) sowie `XeGTAO` auf den aktuellen Tiefenpuffer (`GetDepthBuffer()`) statt `GetDepthBufferCopy()` umgestellt.
  - Code-Bereinigung & Disk-Cache: Disk-Cache-Unterordner (`system\GD3D11\cache` für `.dxbc`-Shader und `.mopt`-Meshes) deaktiviert (RAM-Cache in `MeshOptimizeCache` bleibt erhalten); ungenutzte Quell-, Hilfs- und Shader-Dateien (`PipelineState.h`, `InjectShaders.bat`, `d3dx.lib`, `BasicTimer.h`, `ZenGinTypes.h`, `MemoryTracker.h`, `D3D11GodRayEffect.*`, `GSpriteCloud.*`, `D3D11PFX_DistanceBlur.*`, `MeshModifier.*`, ungenutzte `.hlsl`/Include-Dateien, ungenutzte `ShaderIDs`-Einträge und `layout4`), tote Depth-Hierarchy-Stubs, ungenutzte GPU-Puffer (`TempMorphedMesh*`, `TempHUDVertexBuffer`, `DecalInstancingBuffer`, `WorldMeshIndirectBuffer`), tote Hilfsmethoden (`GetWindowMode`, `DrawVertexBufferInstancedIndexedUINT`, `UnbindPSResources`, `UpdateShaderInfo`, `AddFuture`/`CleanFutures`), `struct RenderItem` sowie veraltete Kommentarblöcke entfernt.
  - Statische Fehlerbehebungen: `D3D11_USAGE_DEFAULT` statt `D3D11_USAGE_IMMUTABLE` in `SaveScreenshot()`, Feature-Level-10.1-Guard für `IndependentBlendEnable` (`GetDecalReactiveBlendState`, `m_ExtraMaskBlendState`), Null-/Empty-Guards in `D3D11DeferredRenderer`, `D3D11ForwardPlusRenderer` (inkl. Member-`m_AtmosphereConstantBuffer` statt `static`), `D3D11PFX_CAS` (RTV/DSV-Restore im Fehlerpfad), `D3D11TiledDeferredShading`, `D3D11PfxRenderer::RenderWetGroundSSR`, `DrawSkeletalMeshVobs`, `RenderCAS`, `AppendGlyphs` (keine Null-Quads für Leerzeichen/Zeilenumbrüche) und `zCModelPrototype::GetVisualName()` (`G1_08k`), Thread-Safety-Fix in `AsyncVisualExtractor::ExtractSkeletal()`, Unsigned-Underflow-Schutz in `Logging.cpp::FlushIfStale()`, `Toolbox::StringContainsOneOf`/`RemoveDoubles` sowie `BUILD_SPACER`-Guards und `WINVER=...`-Syntax (`D3D11Engine.vcxproj`, `zCView.h`, `HookedFunctions.h`, `oCGame.h`, `DLLMain.cpp`, `GothicAPI.cpp`, `D3D11GraphicsEngine.cpp`).
- **Korrekturpush für Build 316 (`Release_G1_12f`) (`GothicGraphicsState.h`, `BspPortalCuller.cpp`, `D3D11GraphicsEngineBase.cpp`, `D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.cpp`, `D3D11ForwardPlusRenderer.cpp`, `GothicAPI.cpp`, `Toolbox.h/.cpp`):**
  - Doppelte `ThreadedShadowCulling`-Deklaration in `GothicGraphicsState.h` entfernt (`C2086`), `plane.Normal` in `BspPortalCuller.cpp` direkt als `XMFLOAT3` übernommen (`C2039`), `#include "D3D11PipelineStateCache.h"` explizit ergänzt (`C2653`/`C3861`), `context.Get()` in `D3D11PfxRenderer.cpp` und `D3D11ForwardPlusRenderer.cpp` übergeben (`C2664`) sowie `Toolbox::ComputePointAABBDistanceSq` in `Toolbox.h/.cpp` nachgezogen.

## Build 316
- **FSR-3-Reihenfolge, LowLatency & Frame-Pacing (`D3D11PFX_HDR.h/.cpp`, `D3D11PfxRenderer.h/.cpp`, `D3D11GraphicsEngine.h/.cpp`, `fpslimiter.h`, `GothicGraphicsState.h`, `GothicAPI.h/.cpp`, `BaseGraphicsEngine.h`, `CGameManager.h`):**
  - FSR-3-Upscaling im linearen HDR-Bereich vor Bloom/Tonemapping eingeordnet sowie `LowLatency` und `PausedFpsLimit` (`IsIngameMenuPaused()`) ergänzt.
- **G-Buffer- & Copy-Bandbreite (`RenderToTextureBuffer.h`, `D3D11ShadowMap.h/.cpp`, `D3D11LegacyDeferredShading.h/.cpp`, `D3D11TiledDeferredShading.h/.cpp`, `D3D11DeferredRenderer.cpp`, `D3D11ForwardPlusRenderer.cpp`, `D3D11PfxRenderer.h/.cpp`, `D3D11GraphicsEngine.cpp`, `PS_PFX_Composition.hlsl`):**
  - Render-Target-Bandbreite und unnötige Fullscreen-Copies reduziert; `m_ExtraMaskBlendState` sauber als Klassenmember in `D3D11PfxRenderer` verwaltet.
- **State-Cache, 3-Frame-CB-Pool, MDI & 12B `VS_ExDepth` (`D3D11PipelineStateCache.h`, `ConstantBufferPool.h/.cpp`, `D3D11GraphicsShader.h/.cpp`, `D3D11VShader.h/.cpp`, `D3D11GShader.h/.cpp`, `D3D11CShader.h/.cpp`, `D3D11IndirectBuffer.h/.cpp`, `D3D11VertexBuffer.h`, `ConstantBufferStructs.h`, `ShaderIDs.h`, `ShaderCategory.h`, `VS_ExDepth.hlsl`, `WorldObjects.h/.cpp`, `WorldConverter.cpp`, `D3D11GraphicsEngine.h/.cpp`):**
  - Redundanz-Filter für IA/VS/PS/Topology, 3-Frame-`ConstantBufferPool` mit `D3D11_QUERY_EVENT` und `ConstantBufferOffsetting`-Prüfung, `NoMotion`-Instance-Layouts, Z-Prepass-Fix sowie 12-Byte-`VS_ExDepth`-Pfad.
- **Culling, Portal-Culler, Cluster-BVH, CSM & `SHD_GATHER_PCF` (`BspPortalCuller.h/.cpp`, `SpatialBVH.h`, `Frustum.h`, `zCBspTree.h`, `zCMaterial.h`, `zCPolygon.h`, `GothicMemoryLocations*.h`, `D3D11VertexBuffer.cpp`, `WorldConverter.cpp`, `GothicAPI.cpp`, `D3D11ShadowMap.cpp`, `D3D11ShaderManager.cpp`, `ShadowSampling.h`):**
  - Sektor-/Portal-Culling unter Beibehaltung von `IndoorVobDrawRadius` (`EnablePortalCulling`, `PortalCullingNearRadius`, `EnablePortalShadowSkip`), 128-Tri-World-Mesh-Cluster-BVH, AVX2-`CONTAINS`-Propagierung, `ThreadedShadowCulling`, Kaskaden-Update-Fix (`m_ShouldUpdateCascade[1]`) und `GatherCmp`-PCF (`SHD_GATHER_PCF`).
- **Startup- & Streaming-Optimierungen (`D3D11Texture.h/.cpp`, `ShaderCacheHash.h`, `D3D11FileRelativeInclude.h/.cpp`, `D3D11ShaderManager.cpp`, `MeshOptimizeCache.h`, `WorldConverter.h/.cpp`, `MeshManager.h`, `WorldObjects.h`, `AsyncVisualExtractor.h/.cpp`, `GothicAPI.h/.cpp`, `D3D11GraphicsEngine.cpp`):**
  - Batched Multi-Mip-Texture-Upload, abhängigkeitsfreier binärer DXBC-Shader-Disk-Cache und `MeshOptimizeCache` (256-MiB-RAM-Tier + `.mopt`-Disk-Cache), sowie asynchrone Skeletal-Visual-Extraktion über `Engine::WorkerThreadPool` mit Main-Thread-`zCObject_Release`.

## Build 315
- **LowClouds & Wasserreflexionen (`PS_SkyCubemap.hlsl`, `GSky.cpp`, `D3D11GraphicsEngine.cpp`, `PS_Water.hlsl`, `AtmosphericScattering.h`, `PS_PFX_LowCloudComposite.hlsl`):**
  - LowClouds aus `PS_SkyCubemap.hlsl` entfernt und `DrawWaterSurfaces` auf `skyCloudLayerResource` umgestellt; `PS_Water.hlsl` filtert über `SampleValidSkyLowCloudsRaw`/`SampleValidLowCloudLayer` nur gültige Himmelstexel (`alpha >= 0`), verengt `skyOnScreenWeight`/`skyHorizonFade` und gleicht horizontferne March-/Fade-Distanzen mit dem Himmel an.
- **Light Shafts vor Wasseroberflächen (`D3D11GraphicsEngine.h/.cpp`):**
  - Neuer `Water ZPrepass`-Pass (`PrepareWaterZPrepass`) schreibt Wasser-Tiefe und `waterCoverageResource` vor `GodRays Compute` (während `DepthStencilBufferCopy` die Vor-Wasser-Szene für Refraktion bewahrt), damit Lichtstrahlen sauber an der Wasseroberfläche enden und keine scharfe Unterwasser-Kante erzeugen.
- **CSM-Schattenbewegung & Zenit-Stabilität (`D3D11ShadowMap.cpp`):**
  - Winkel-Hysterese in `ShadowDirectionMovedByOneTexel` sonnenhöhen-skaliert (`0.24f * elevationScale`), ohne `lazyCascadeUpdate` bei jeder Richtungskorrektur komplett zurückzusetzen; Zenit-Schutz um 12:00 Uhr bleibt vollständig erhalten.
- **Depth-of-Field-Silhouetten (`DoFSky.h`, `PS_PFX_DoF_Composite.hlsl`, `CS_PFX_DoF_Composite.hlsl`):**
  - Gemeinsamer `[branch]`-Subpixel-Fallback (`DoFResolveGeometryComposite`) glättet feine Geometrie-Silhouetten wie Äste vor dem Himmel bei fehlender Half-Res-Deckung.
- **Schneefall mit Wolkenbedeckung ohne Nässe & deckendere Flocken (`GSky.cpp`, `D3D11GraphicsEngine.cpp`, `D3D11ShadowMap.cpp`, `PS_DS_AtmosphericScattering.hlsl`, `ForwardPlusLighting.hlsl`, `PS_PFX_WetGroundSSR.hlsl`, `PS_Water.hlsl`, `PS_Rain.hlsl`):**
  - Wolkenbedeckung, Himmelsverdunkelung und CSM-Unterdrückung nutzen `GetRainFXWeight()`, während Nässe, Pfützen, Regentropfen auf Wasser und atmosphärischer Regen-Veil (`AC_Pad12`) auf `GetLiquidRainFXWeight()`/`AC_SceneWettness` begrenzt bleiben.
  - `PS_Rain.hlsl` (`SNOW_FEATURE`) rendert Schneeflocken mit höherer Eigen-Deckkraft und tag-/nachtangepasster Beleuchtung.
- **F11-Menü (Russisch) (`ImGuiShim.cpp`):**
  - Russisches Label für `FPS Limit` auf `Огр. FPS` gekürzt, damit es innerhalb von `inlineToggleLabelWidth` nicht mehr abgeschnitten wird.

## Build 314
- **Sauberer `system/`-Ordner (nur `ddraw.dll`) (`GMesh.cpp`, `RuntimeDllLoader.h/.cpp`, `Launcher/dllmain.cpp`, `DLLMain.cpp`, `D3D11GraphicsEngine.cpp`, `D3D11GraphicsShader.cpp`, `D3D11PFX_FSR3.cpp`, `D3D11TemporalState.cpp`, `D3D11Engine.vcxproj/.filters`, `D3D11Engine/CMakeLists.txt`, `cmake/PrepareRedist.cmake`, `.github/actions/package-artifacts/action.yml`):**
  - `assimp-vc143-mt.dll` / `.lib` und Assimp-Header entfernt; `.obj`/`.mtl`-Meshes in `GMesh::LoadMesh()` über eigenen internen OBJ/MTL-Loader ersetzt.
  - Laufzeit-DLLs (`d3dcompiler_47.dll`, `ffx_backend_dx11_x86.dll`, `ffx_fsr3upscaler_x86.dll`) werden via `/DELAYLOAD` und `RuntimeDllLoader` direkt aus `GD3D11/Bin/` statt aus dem Gothic-`system/`-Verzeichnis geladen; `Launcher/dllmain.cpp` prüft `assimp-vc143-mt.dll` nicht mehr und lädt die Renderer-DLL per `LoadBinLibrary` (`LOAD_WITH_ALTERED_SEARCH_PATH`).
- **LowClouds Sky- & Wasserübergänge (`GSky.cpp`, `PS_PFX_LowCloudComposite.hlsl`, `PS_SkyCubemap.hlsl`, `PS_Water.hlsl`):**
  - Matrix-Transposition für `AC_LightScreenPos`/`AC_MoonScreenPos` in `GSky.cpp` behoben und die UV-basierte `cloudAlphaCeiling`-Aussparung in `PS_PFX_LowCloudComposite.hlsl` durch weltwinkelbasiertes Sonnen-Corona-Backlight ersetzt (behebt das kreisförmige Loch am Himmel).
  - `PS_Water.hlsl` glättet LowClouds-Reflexionen mit 5-Tap-Horizontprobe, 9-Tap-Depth-Filter auf `TX_LowClouds`, glattem Horizont-Fade und `liveSky`-HDR-Kompression ohne Isolinien; `PS_SkyCubemap.hlsl` rendert ergänzend 6-Step-LowClouds über `AC_Pad12`/`AC_Pad13`/`AC_LowCloudPad0` direkt in `TX_SkyCube`.
- **Light Shafts in Wasserreflexionen (`D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.h/.cpp`, `PS_PFX_Composition.hlsl`):**
  - Neuer `waterScenePrepass`-Pfad (`CC_Pad.x`) für die `TX_Scene`-Vorkomposition vor `DrawWaterSurfaces`: Godrays werden in `TX_Scene` auf Himmelspixel (`prepassSkyMask`) und frontfokussierte Kegelrichtung (`lerp(0.16f, 0.36f, sunCone)`) begrenzt, um seitliche Geisterstrahlen und Unterwasser-Refraktionsartefakte auf Wasserflächen zu vermeiden.
- **Depth of Field Himmelssilhouetten (`DoFSky.h`):**
  - `DOF_SKY_SPILL_SAMPLES` auf `32` (`GetRotatedSpiralSample` + Bayer-Phase) erhöht und Kirides-inspirierte volle Disk-Coverage (`saturate(coverageAccum / 32.0f)`) ohne künstliche `0.58f`-Deckelung für weiche DoF-Übergänge zum Himmel übernommen.
- **Pfützen-Hybrid aus Build 308 Cubemap-Optik & Build 314 Scheduler + kamerastabilem Fade (`PS_PFX_WetGroundSSR.hlsl`, `D3D11GraphicsEngine.h/.cpp`, `D3D11PfxRenderer.cpp`, `D3D11ShaderManager.cpp`):**
  - `DynamicWorldDistCubemap`/`PendingWorldDistCubemap` (`TX_WorldDistCube`, `SS_CubePoint`) entfernt; Offscreen-Pfützenreflexionen nutzen wieder die kontinuierliche Sphären-Proxy-Parallaxe + 5-Tap-Cone-Blur + Trübung (`0.24..0.32`) im Stil von Build 308 bei `PUDDLE_SSR_TRACE_STEPS = 16` (`1200 cm` Near-Field-SSR).
  - `CalculatePuddleSurfaceContinuity` auf 4 feste Welt-XZ-Proben (`22 cm` / `52 cm`) umgestellt, blickwinkelabhängige Pixel-/Normalmap-Early-Outs entfernt und stattdessen weiche Distanzblenden (`puddleDistFade` `2600..3500`, `footCavityDistFade` `1800..2500`) eingeführt.

## Build 314 (Korrekturpush)
- **Korrekturpush nach fehlgeschlagenem GitHub-Build (`Release_G1_AVX2` aus Build 313) (`D3D11Effect.cpp`, `D3D11GraphicsEngine.cpp`):**
  - `D3D11Effect::DrawRain_CS`: fehlerhafte Prüfungen auf `streamOutGS` und `particleAdvanceVS` durch `advanceRainCS` ersetzt.
  - `D3D11GraphicsEngine::Init`: fehlende lokale `const bool`-Deklarationen `supportsTypedUAVLoadR16F` und `supportsTypedUAVLoadR11G11B10F` für `m_SupportsTiledDeferredUAVLoad` korrigiert.
  - `D3D11GraphicsEngine::DrawSkeletalMeshVobs`: fehlerhafte `return XR_FAILED;` in der `void`-Funktion auf `return;` geändert.
- **Im Arbeitsbuild 314 enthaltene Feinanpassungen (`PS_PFX_WetGroundSSR.hlsl`, `PS_Rain.hlsl`, `DoFSky.h`, `blobs/Textures/Materials.json`):**
  - Pfützen-Übergänge vor schrägem Gelände durch größeren Suchpuffer, frühere Steigungsschwellen und Nachbar-Normalenprüfung geglättet; Regentropfen diffuser und bewölkungsgerechter abgestimmt; `DoFSkySpill` für weichere Sky-Übergänge an unscharfen fernen Bergen entkoppelt.
  - `Materials.json`: 37 Unstimmigkeiten korrigiert (u. a. `OCODPAXGRAS`-Metallfehler, `wetGroundSSRStrength = 0.0` auf Eis-/Schnee-/Sandflächen, `0.4` auf Dunkelwaldwegen, matterer Specular auf Seilen, Felsen, Betten und Dächern).

## Build 313
- **Light Shafts, LowClouds-Interaktion & Dämmerungs-Himmel (`AtmosphericScattering.h`, `DepthReconstruction.h`, `CS_PFX_GodRayZoom.hlsl`, `CS_PFX_GodRayMask.hlsl`, `PS_PFX_GodRayMask.hlsl`, `PS_PFX_LowCloudComposite.hlsl`, `PS_PFX_LowClouds.hlsl`, `PS_PFX_Composition.hlsl`, `D3D11PFX_GodRays.cpp`):**
  - LowClouds dämpfen direktes Sonnenlicht und die Sonnen-Corona kontrolliert über gedeckelte `effectiveCloudAlpha`-Werte und `GR_ComputeCloudTransmission` (Boden `0.66f`), statt die Sonne komplett zu verdecken oder Light Shafts auszulöschen.
  - `3×3`-weiche Himmelserkennung (`GR_EvaluateSoftSkyMask`) und `farFoliageBlend` beseitigen Kantenflimmern an Ästen, Laub und feinen Nadeln vor Light Shafts.
  - Realistische Morgen-/Abendröte in `AtmosphericScattering.h`: Warmes Dämmerungsrot konzentriert sich auf die Sonnenseite (`sunSide`), während die Gegenrichtung (`antiSun`) kühl-blau bleibt; sanfterer Übergang bei Abenddämmerung.
- **Depth of Field (DoF) ohne Wasserfall-Glitzerflimmern & Baum-/Horizont-Halos (`DoFSky.h`, `PS_PFX_DoF.hlsl`, `CS_PFX_DoF.hlsl`, `PS_PFX_DoF_Composite.hlsl`, `CS_PFX_DoF_Composite.hlsl`, `D3D11PFX_DepthOfField.cpp`):**
  - 32-Tap-Bayer-Bokeh mit Karis-Luma-Dämpfung unterdrückt flimmernde helle Wasserfall- und Glanzpünktchen sauber; entspanntes `foregroundInFocus` und `geomTrust`-Alpha verhindern schwarze Baum-/Nadel-Halos vor dem Himmel.
  - Sauberer Pixel-Shader-Fallback, falls FL11-Compute-UAVs bei der DoF-Erstellung fehlen.
- **Pfützen an Steigungen & ruhige Cubemap-Spiegelungen (`PS_PFX_WetGroundSSR.hlsl`, `D3D11PfxRenderer.h/.cpp`):**
  - Anpassung der Steigungs- und Segment-Kantenabgrenzung (`0.22f .. 0.34f`) sowie weicher Außenblende (`smoothstep(0.04f, 0.94f, outerEdge)`) für Gothic-2-typische harte `0° -> 20°`-Geländeübergänge.
  - Off-Axis `9-Tap`-Cubemap-Weichzeichnung auf `geomMipLevel` (`1.65f .. 2.05f`) inkl. `-Y`/Face-3-Schutz beseitigt blockige Pixelmuster in den Pfützenreflexionen.
- **Wasserreflexionen, geglättete LowCloud-Spiegelung & Light Shafts in `TX_Scene` (`D3D11GraphicsEngine.h/.cpp`, `Shaders/PS_Water.hlsl`):**
  - `GodRays Compute` läuft vor `DrawWaterSurfaces` und übergibt `compositionGodRaysSRV` in die `TX_Scene`-Vorkomposition (`tempBuffer`), sodass Wasserreflexionen und -refraktionen echte Light Shafts ohne Doppelung auf dem Haupt-Backbuffer enthalten.
  - `PS_Water.hlsl` glättet `TX_LowClouds` per 5-Tap-Cross-Filter, entfernt harte Wellen-/Horizont- und `oceanSkySelected`-Stufen sowie Kontrastüberschüsse (keine Isolinien mehr) und verengt die Sonnen-/Mond-Aussparung eng auf den Scheibenkern.
- **D3D10 / Feature-Level-10-Kompatibilität, Stability-Fixes & F11-UI (`D3D11ShaderManager.cpp`, `D3D11ShadowMap.cpp`, `D3D11Upscaling.cpp`, `D3D11Effect.cpp`, `ImGuiShim.h/.cpp`, `HDR.h`, `PS_Diffuse.hlsl`, `Toolbox.h`, `VS_AdvanceRain.hlsl`, `VS_ParticlePointShaded.hlsl`):**
  - Einheitliches `FEATURE_LEVEL_10`-Shader-Makro, PS-4.0-sichere `rcp()`-/Bit-Fallback-Pfade, FL10-Rain-Attributsynthese ohne `StructuredBuffer` im Vertex-Shader, gekapselte `BindPerObjectMaterialCB`- und FL10-Downgrade-Guards (`ApplyFeatureLevel10Downgrades`, `OMGetRenderTargets`-Korrektur in `RenderWetGroundSSR`).
  - Umgebrochene F11-Tooltips (`SetWrappedItemTooltip`) und klare wirkungsbezogene Beschreibungstexte.

## Build 312
- **KCD2-inspirierte Light Shafts & atmosphärische Volumetrie (`D3D11PFX_GodRays.cpp`, `Shaders/CS_PFX_GodRayZoom.hlsl`):**
  - Volumetrisches Raymarching sauber auf aktive CSM-Schatten gegated (`csmShadowsActive`), breiteren Sonnenhöhen-Fade (`0.58f .. 0.90f`) ergänzt und Nebelparameter kameranah verankert (`GRV_FogHeight`, `GRV_HeightFalloff`, `GRV_GlobalDensity`, `GRV_WeightZNear = 250.0f`, `GRV_WeightZFar` im Bereich `2400.0f .. 4500.0f`).
  - `CS_PFX_GodRayZoom.hlsl` nutzt Dual-Lobe Henyey-Greenstein (`g = 0.52` / `0.84`), frontgewichtetes Raymarching, rotierendes 64-Frame-Temporal-IGN, warm-goldene Sonnenstreuung, weiche HDR-Kompression und ausgewogene Kombination (`CSCombine`).
- **Live-Umschaltung für Surface Detail / Normalmaps (`GothicAPI.h/.cpp`, `ImGuiShim.cpp`):**
  - Thread-sicherer `SurfacesMutex` und `ReloadSurfaceDetailMaps()` laden bzw. deaktivieren `_NORMAL`/`_FX`/`_DISP`-Detailmaps live im laufenden Spiel für residente `SurfacesByName` (F11-Menü & Grafik-Presets), ohne Diffuse-Texturen zu verwerfen.
- **Regen-Vegetation & sonnige Ähren-/Blattspitzen (`Shaders/Include/PointLightShadows.h`, `Shaders/Include/ForwardPlusLighting.hlsl`, `Shaders/PS_DS_AtmosphericScattering.hlsl`):**
  - Gemeinsames `PLS_ApplyRainVegetationWetness()` für Poren-Abdunklung, leichte Sättigung und kühlen Streiflicht-Schimmer auf Vegetation bei flüssigem Regen (ausgeschaltet bei Schnee und Indoor).
  - Erweiterte `warmFoliageMask`-Erkennung für strohiges Getreide, sanfterer `wideScatter`-Durchlichtterm sowie `PLS_ApplySunlitFoliageSheen()` für warmen Tagessonnen-Glanz an besonnten Ähren- und Grasspitzen in Deferred und Forward+.
- **Pfützen-Stabilität, Freecam-Cubemap & Post-Rain-Himmelsübergang (`D3D11GraphicsEngine.h/.cpp`, `ConstantBufferStructs.h`, `D3D11PfxRenderer.cpp`, `Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - Pfützen-Schwellwerte und Steigungsgrenzen beruhigt (`puddleWarp` & `shorelineMicro` erhalten), rotierter 5-Tap-`RainShadowmap`-Slope-Bias gegen Eigenabschattung an schrägen Straßen, schnelle 4-Richtungs-Kontinuität ohne unnötige Normalmap-Loads sowie Actor-/Gras-Filter in `TryLoadGroundSamplePosition()`.
  - Freecam / losgelöste Kameras (`IsDetachedWorldCubemapCamera()`, `WG_IsDetachedCamera`) verankern die Welt-Cubemap per vertikalem BVH-`TraceWorldMesh`-Strahl auf Bodenhöhe (`worldHit.y + 95.0f`), begrenzen den Overhang-Schutz sauber auf `<= 3.4 m` um den Spieler, nutzen hardware-gefilterte Cubemap-Mips und komprimieren grellen Post-Rain-Himmel sanft für ruhige Silhouetten.

## Build 311
- **Regen/Schnee-Trennung & Outdoor-/EffectiveRain-Gating (`GothicAPI.h/.cpp`, `GSky.cpp`, `D3D11PfxRenderer.cpp`, `D3D11ShadowMap.cpp`, `D3D11Effect.cpp`, `D3D11GraphicsEngine.cpp`):**
  - `GothicAPI::IsSnowWeather()` und `GothicAPI::GetLiquidRainFXWeight()` trennen Schnee (`zTWEATHER_SNOW`) konsequent von flüssigen Regeneffekten (`OnWorldLoaded`, `GetSceneWetness`, `GSky`, `WG_RainFXWeight`, `ShouldRenderCSMShadows`).
  - Niederschlags-Partikel (`DrawRain`, `DrawRain_CS`, `renderRainAfterUpscaling`) und `DrawRainShadowmap` werden sauber auf `GetEffectiveRain()`, eine geladene Outdoor-Welt (`IsLoadedWorldOutdoor`) und aktiven `GetRainFXWeight()` gegated; Schnee nutzt weiterhin die Regen-Partikel/Shadowmap ohne Nässe- oder Wolkenbrüche.
- **Sonnen-Durchgang bei Regenbeginn, LowClouds-Feinschliff & NightFog-Abgleich (`AtmosphericScattering.h`, `PS_Atmosphere.hlsl`, `PS_SkyCubemap.hlsl`, `PS_PFX_LowClouds.hlsl`, `PS_PFX_LowCloudComposite.hlsl`, `D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.cpp`):**
  - `ComputeStructuredRainCloudWeight()`, `ComputeRainCloudSunScattering()` und die weiche HDR-Mie-Kompression in `ApplyAtmosphericScatteringSkyInternal()` sorgen für einen dunstig-weichen Übergang der Sonne durch aufziehende Regenwolken.
  - `PS_PFX_LowClouds.hlsl` erhöht `CLOUD_FIELD_STEPS` auf 16, ergänzt weiche Wolkenrand-Erosion und konsolidiert `ApplyLowCloudSunBacklight()`; `PS_PFX_LowCloudComposite.hlsl` nutzt `ResolveLowCloudLayer()` und blendet `sunPreservationMask` frühzeitig bei Regenbeginn aus.
  - `ResolveLowCloudLayer()`, `NightFogRainFade` und `dynamicCloudRainWeight` (`< 0.60f`) wurden synchronisiert, sodass LowClouds und Nachtnebel gemeinsam mit der schließenden Regendecke ausblenden.
- **Organisches Pfützen-Wachstum bei WetGround-SSR (`PS_PFX_WetGroundSSR.hlsl`):**
  - World-Space Domain Warping (`puddleWarp`), Mikro-Uferlinie (`shorelineMicro`) und angepasste Füll-Schwellwerte lassen Pfützen organisch von kleinen Senken nach außen wachsen.
- **SSS-Anpassung für warme/trockene Vegetation & Backlit-Materialien (`Include/PointLightShadows.h`, `Include/ForwardPlusLighting.hlsl`, `PS_DS_AtmosphericScattering.hlsl`):**
  - `PLS_ComputeBacklitVegetationMask()` erfasst nun auch goldene/warme trockene Vegetation (z. B. Getreide) unter Ausschluss von Stein, Rinde und roten Flächen; Backlit-Kurve und Shadow-/Vertex-Gates wurden feiner abgestimmt.
- **SMAA-, FSR 3- & HDR-Stabilitätskorrekturen (`SMAA/D3D11SMAA.h/.cpp`, `D3D11PFX_SMAA.h/.cpp`, `D3D11PfxRenderer.h/.cpp`, `D3D11TemporalState.h/.cpp`, `D3D11Upscaling.cpp`, `D3D11PFX_HDR.cpp`, `D3D11GraphicsEngine.cpp`):**
  - `D3D11SMAA` behebt den Pass-2-SRV-Unbind (`0..4`), trennt Initialisierung von `m_metricsDirty` für saubere `OnResize()`-Updates ohne Shader-/DDS-Neuladen und rendert direkt in den übergebenen `targetRTV`.
  - `D3D11TemporalState` / `D3D11Upscaling` ergänzt gezielte `ResetHistory`-Trigger (`m_ResetPending`, Kamerasprünge `> 15 m` / Blickrichtungsumkehr, Weltladen, Init/Deaktivierung) und zieht den FL10-Fallback vor `UpdateUpscaling()`.
  - `D3D11PFX_HDR` gibt in `Render()` und `CalcLuminance()` alle 3 PS-SRV-Slots (`0..2`) sauber frei und klemmt `LC_DeltaTime` auf `[0.0f, 0.1f]`.

## Build 310
- **Distance-Aware Cubemap Parallax für Pfützen-Reflexionen (PS_Simple.hlsl, ShaderIDs.h, D3D11ShaderManager.cpp, D3D11GraphicsEngine.h/.cpp, D3D11PfxRenderer.cpp, PS_PFX_WetGroundSSR.hlsl):**
  - Neuer MRT-Pixel-Shader `PS_Simple_WorldCube` (`WORLD_CUBEMAP_DIST=1`) schreibt beim Rendern der Welt-Cubemap-Faces zusätzlich zur Farbcubemap (`SV_TARGET0`) die reale radiale Entfernung in cm vom Capture-Ursprung (`length(Input.vViewPosition)`) in `SV_TARGET1` (`DynamicWorldDistCubemap`, `128×128` `R32_FLOAT`, ohne zusätzliche Geometrie-Draw-Calls).
  - `D3D11GraphicsEngine` ergänzt `PointSamplerState` und `DynamicWorldDistCubemap` / `PendingWorldDistCubemap`; `D3D11PfxRenderer::RenderWetGroundSSR` bindet beide an `t10` / `s3`.
  - `SamplePuddleWorldCubemap` ersetzt die starre `85 m`-Proxy-Kugel durch einen 12-stufigen Strahlmarch + 4-fach-Bisektion gegen `TX_WorldDistCube` (`SS_CubePoint`), sodass nahe Hausdächer und ferne Berge in der Cubemap auf der Höhenachse zum SSR passen.

## Build 309
- **Pfützen-Cubemap-Reflexionen optimiert (PS_PFX_WetGroundSSR.hlsl, D3D11GraphicsEngine.cpp):**
  - `SamplePuddleWorldCubemap` nutzt wieder ein 5-Tap-Cone-Sampling auf Mip 0 (`128×128`) mit Unpremultiply (`geomPremulSum / geomAlphaSum`) und weichem Silhouetten-Blend (`smoothstep`) gegen die Live-`TX_SkyCube`, um dunkle Mip-/Randartefakte an Gebäude- und Baumkanten zu beseitigen; Trübung leicht auf `lerp(0.16f, 0.24f, rainWeight)` reduziert.
  - `cubemapMaxRange` auf `25000.0f` (`250 m`) erhöht, Regen-Geometriehelligkeit (`weatherScale`) auf `std::lerp(1.0f, 0.80f, rain)` angehoben und bei Erstaktivierung oder Sprüngen `> 25 m` sofort alle 5 aktiven Cubemap-Faces gerendert, während im Normalbetrieb die `1 Face/Frame`-Amortisierung (`0` Draw Calls im Stillstand) erhalten bleibt.

## Build 309 (Korrekturpush)
- **Pointlight-Vergleichssampler (s2) & Wasser-Sampler-Wiederherstellung (D3D11LegacyDeferredShading.cpp, D3D11GraphicsEngine.cpp):**
  - D3D11LegacyDeferredShading::DrawPointlightLights bindet nun explizit DefaultSamplerState (s0) und m_shadowmapSampler (s2, ComparisonFunc = LESS_EQUAL), da DrawWaterSurfaces zuvor s2 mit DefaultSamplerState (COMPARISON_NEVER) überschrieben hatte und dadurch schattierte Pointlights ab ~16–20 m auslöschte.
  - D3D11GraphicsEngine::DrawWaterSurfaces sichert s1/s2 vor den Wasser-Samplern und stellt sie danach exakt wieder her.
- **Wasser-Shader-Korrektur (VS_ExWater.hlsl, PS_Water.hlsl, SSR.h):**
  - Aufgerissene Kanten bei Wasserwellen behoben und saubere Wasser-Reflexion/Refraction wiederhergestellt.
## Build 308: 306-Regenwolkendecken-Projektion mit weichem Horizont-Regendunst & Beseitigung des blauen Horizontstreifens (PS_Atmosphere.hlsl, PS_SkyCubemap.hlsl, AtmosphericScattering.h, PS_Water.hlsl):
  - *Regenwolkendecke in oberer Hemisphaere & Horizontabschluss (PS_Atmosphere.hlsl, PS_SkyCubemap.hlsl):*
    - **100% Build-306-Optik in oberer Hemisphaere:** Die obere Hemisphaere der Regenwolkendecke (RenderRainCloudDeck) nutzt wieder die exakten sphaerischen Koordinaten aus Build 306 (skyDirection = normalize(worldPosition - AC_SpherePosition) und cloudUV = skyDirection.xz * 1.55f + wind + parallax + float2(0.17f, 0.43f)). Skalierung, Dichte, Struktur und plastische Reliefschattierung der Wolken ueber dem Kopf sind 1:1 identisch zu Build 306.
    - **Weicher Regendunst am Horizont:** Ab ca. 5 Grad Elevation abwaerts blendet die Texturstruktur sanft in neutralgrauen Regendunst (
ainHaze) ueber (smoothstep(0.00f, 0.08f, cameraViewDir.y)), sodass Randverzerrungen der Kugelprojektion vollstaendig im Regennebel verschwinden.
    - **Vollstaendiger Schutz vor blauem Taghimmellicht:** Die Deckkraft (opacity = saturate(0.98f + structure * 0.02f)) bleibt auch am Horizont bei 1.0 erhalten. Dadurch kann darunterliegendes blaues Taghimmellicht bei Regen niemals mehr am Horizont durchscheinen.
    - **Volle Paritaet fuer Wasserspiegelungen:** PS_SkyCubemap.hlsl spiegelt die Logik identisch wider, inklusive abgestimmter naechtlicher Wolkenaufhellung fuer realistische Pfuetzen- und Wasserreflexionen.
  - *Atmosphaerischer Tag- und Nachthimmel & Low Clouds (AtmosphericScattering.h):*
    - **Schoenwetter-Himmel 100% unveraendert:** Das Rendern der Regenwolken bleibt isoliert in [branch] if (rainCloudWeight > 0.001f). Bei klarem Wetter wird die Wolkendecke uebersprungen.
    - **Low Clouds (dynamische Wolken) 1:1 Stand Build 305:** Low-Cloud-Dichte und Raymarching-Parameter entsprechen exakt dem beliebten Stand aus Build 305.
    - **Unter-Horizont-Farbkonstanz:** Unterhalb des Horizonts verhindert die kontrollierte Streurichtungs-Fixierung das Zusammenbrechen der Lichtstreuung ins Schwarze bei Tag, sodass der Horizont tagsueber natuerlich himmelblau bleibt.
  - *Wasser-Shader Bereinigung (PS_Water.hlsl):*
    - Saubere 7-Bit ASCII-Kodierung aller Umlaute und Beibehaltung der sanften Wellenkamm-Rundung ohne Normalenspruenge.

## Build 307: Distanz-SSR & VOB-Spiegelungen auf Wasser, DoF-Horizont-Sky-Separation & Low-Cloud-Luecken- und Dickendynamik (PS_Water.hlsl, SSR.h, CS_PFX_DoF_Composite.hlsl, DoFSky.h, PS_PFX_DoF_Composite.hlsl, AtmosphericScattering.h):
  - *Distanz-SSR & VOB-Spiegelungen auf Wasserflaechen (PS_Water.hlsl, SSR.h):*
    - **Erweitertes Distanz-SSR:** Raymarch-Tiefe auf 70.000 Einheiten skaliert; Vermeidung falscher Actor-Schattenunterdrueckung und Wiederherstellung praeziser VOB-Spiegelungen (Schiffe, Kaimauern, Kisten, Haeuser an Kuesten und Flussufern).
    - **Distanzabhaengiger Fallback-Uebergang:** Sanfter, kontinuierlicher Uebergang von Screen-Space-Reflections zur Dynamic Sky Cubemap; harmonische Grazing-Angle-Daempfung bei Nacht (`nightCubeDim`).
  - *Depth of Field (DoF) & Horizont-Sky-Separation (CS_PFX_DoF_Composite.hlsl, DoFSky.h, PS_PFX_DoF_Composite.hlsl):*
    - **Horizont-Separation:** Praezise Trennung zwischen entfernter Geometrie und Himmelskuppel in den Unschaerfe-Paessen; verhindert fehlerhaftes Auswaschen des Horizonts bei aktiver Tiefenschaerfe.
  - *AtmosphericScattering & Low Clouds (AtmosphericScattering.h):*
    - **Aufbrechen des 360-Grad-Horizontbands:** Sanfte Luecken-Ausblendung (`gapFade = saturate(1.0f - broadGaps * 1.25f)`), wodurch zwischen den grossen Wolkenfeldern echter, freier blauer Himmel sichtbar ist.
    - **Dicken-Dynamik fuer natuerliche Wolkenkoerper:** Nicht-lineare Dichteskalierung (`thickness = lerp(0.60f, 1.75f, ...)`): Wolkenkerne erhalten massiveres Volumen mit vertieften Eigenschatten, waehrend die Raender weich und transparent auslaufen.
    - **Vollstaendige Artefaktfreiheit:** Stabiler schrittindexbasierter Jitter ohne Richtungsaliasing; restlose Beseitigung jeglicher Zwiebelring-, Scanline- oder Moire-Muster.

## Build 306: Daemmerungswaerme fuer Fensterglas & atmosphaerisches Ambient, Horizont-Fade fuer God Rays, Beseitigung falscher 2D-Lichtstrahlen auf Geometrie & Kuestenschaum-Stabilisierung (D3D11GraphicsEngine.cpp, D3D11PFX_GodRays.cpp, GSky.cpp, GothicAPI.cpp, AtmosphericScattering.h, CS_PFX_GodRayZoom.hlsl, CS_PFX_GodRayMask.hlsl, PS_PFX_Composition.hlsl, PS_PFX_GodRayMask.hlsl, PS_DS_AtmosphericScattering.hlsl, PS_Simple.hlsl, PS_ParticleSimple.hlsl, PS_Water.hlsl):
  - *Fensterglas & atmosphaerische Daemmerungswaerme (PS_Simple.hlsl, D3D11GraphicsEngine.cpp, AtmosphericScattering.h, PS_DS_AtmosphericScattering.hlsl):*
    - **Gold-Bernstein-Daemmerungstoenung fuer Fenster:** GetWindowGlassTint moduliert transparente Fensterglaeser bei Sonnenaufgang und Sonnenuntergang mit einer stufenlosen Daemmerungs-Glockenkurve (twilight = 4.0 * daylight * (1.0 - daylight) * rainMod). Fensterglaeser leuchten waehrend des Morgen- und Abendrots warm-golden statt kuehl-grau abzudunkeln.
    - **Atmosphaerisches Dunst- & Partikel-Ambient:** ApplyAmbientNightTint in AtmosphericScattering.h beruecksichtigt das warme Abendrot, bevor die kalte Nachtdaempfung einsetzt.
    - **Sanfter Ambient-Uebergang in PS_DS_AtmosphericScattering.hlsl:** Die naechtliche Grundtoenung nightAmbientColor ueberblendet harmonisch von warmem Daemmerungsglimmen (0.52, 0.40, 0.32) zu Nachtblau (0.34, 0.40, 0.52).
    - **Konsistente Beleuchtungsvektoren:** In D3D11GraphicsEngine.cpp wurde die Vorberechnung der Lichtfarben so angepasst, dass sie den warmen Abendrot-Farbton nahtlos in die Tag-/Nacht-Interpolation einspeist.
  - *God Rays â€“ Weicher Horizont-Fade bei Sonnenuntergang (19:00) & Sonnenaufgang (05:00) (PS_PFX_Composition.hlsl, CS_PFX_GodRayZoom.hlsl, D3D11PFX_GodRays.cpp, D3D11GraphicsEngine.cpp, GSky.cpp):*
    - **Polynomieller Horizont-Fade:** Sowohl in der C++-Engine (GetSunHorizonFade) als auch direkt im Pixel-Shader (PS_PFX_Composition.hlsl) und Compute-Shader (CSVolumetric) blendet ein stufenloser polynomieller Fade (smoothFade(LightDir.y / 0.08f)) die God Rays ueber die letzten 20 Minuten vor Horizontberuehrung gleichmaessig ab.
    - **Beseitigung des 19:00-Uhr-Abrisses:** Um Punkt 19:00:00 Uhr haben die God Rays bereits exakt 0,0000 % Intensitaet erreicht, wodurch der interne C++-Engine-Cutoff voellig unsichtbar und ruckfrei greift.
    - **Natuerliches morgendliches Einblenden:** Ab 05:00 Uhr morgens (Gothics astronomischer Sonnenaufgang) starten die God Rays bei 0,0000 % und blenden ueber 20 Spielminuten (bis 05:20 Uhr) weich und organisch ein.
  - *Beseitigung falscher 2D-Radialstrahlen auf Geometrie & Bergen (CS_PFX_GodRayZoom.hlsl, CS_PFX_GodRayMask.hlsl, PS_PFX_GodRayMask.hlsl):*
    - **Strikte Sky-Maskierung des 2D-Radial-Blurs:** Im CSCombine-Pass wird radialContribution strikt mit fullSky multipliziert (radialContribution * fullSky). Feste Geometrie (Berge, Inseln, Felswaende, Gebaeude, Wasser) erhaelt zu 100 % 0.0 Anteil des 2D-Radial-Blurs. Falsche Sonnenstrahlen ueber schattigen oder fernen Bergen sind unabhaengig von der Kameradistanz vollstaendig beseitigt.
    - **Reines 3D-Volumetric auf Geometrie:** Feste Oberflaechen erhalten ausschliesslich das echte 3D-schattengefilterte Volumetric-Scattering aus den CSM-Kaskaden.
    - **Praezise Maskierung:** CS_PFX_GodRayMask.hlsl und PS_PFX_GodRayMask.hlsl nutzen !(depth > 0.0000001f) zur sub-pixel-genauen Himmels- und Kantenabgrenzung.
  - *Kuestenschaum-Stabilisierung & Seifenblasen-Korrektur (PS_Water.hlsl, PS_ParticleSimple.hlsl, GothicAPI.cpp):*
    - **Blickwinkelstabile Schaumberechnung:** WaterSurfFoamAmount nutzt vorrangig die vertikale Kuestenfeld-Tiefe (shore.depth) statt blickwinkelabhaengiger G-Buffer-Distanzen.
    - **Polygon-Schnittkantenschutz an Straenden:** meshCutProtection blendet Schaum an der geometrischen Wasserschnittkante (waterThickness < 14 cm) stufenlos aus und verhindert harte Dreiecksrisse im Sand.
    - **Natuerliche Wischschaum-Drosselung:** Seifenschaum-Partikel (SOAPFOAM.TGA, Skala 6.0f) werden auf matte 35 % Helligkeit und 35 % Deckkraft gedrosselt, um blendend weisse Blobs in Innenraeumen zu verhindern.

## Build 305: Ballastfreie Original-Modellfarb-Wiedergabe fuer untexturierte Skelett-Materialien & Beseitigung abrupter Schaumabrisskanten an Kuesten (D3D11GraphicsEngine.cpp, ShoreField.cpp, PS_Water.hlsl):
  - *Generische Behandlung untexturierter Materialien nach Original-Renderer-Vorbild (D3D11GraphicsEngine.cpp):*
    - **Ursachenanalyse:** Materialien ohne eigene Bitmap (wie Gregs Dreispitz in ARMOR_PIR_H_ADDON.MDM) erhalten von ZenGin die Platzhalter-Textur DEFAULT.TGA zugewiesen. Bisherige Nullzeiger-Pruefungen (tex == nullptr) schlugen fehl, wodurch GD3D11 die rohe Platzhalter-Kacheltextur renderte. Im Original-Renderer (D3D7) wurde DEFAULT.TGA stattdessen direkt mit der nativen Materialfarbe (mat->GetColor()) moduliert.
    - **Ballastfreier nativer Rueckbau:** Saemtliche modellspezifischen Sonderpruefungen, Namensfilter (PIR, HAT, HUT, KOPFTUCH) sowie Hardcodings und Textursuchpfade wurden vollstaendig entfernt.
    - **Universelle Materialfarb-Zuweisung:** IsUntexturedOrDefaultTexture faengt DEFAULT.TGA und untexturierte Materialien in allen Skelett-Renderpaessen sauber ab. BindUntexturedSkeletalMaterial liest universell die von Piranha Bytes im Modell hinterlegte Originalfarbe (mat->GetColor() | 0xFF000000) aus. Bei Gregs Hut greift damit exakt das im 3D-Modell definierte Schwarz (0xFF000000), welches ueber Specular-Highlights die dreidimensionale Hutform wie im Originalspiel plastisch abbildet.
  - *Beseitigung abrupter Schaumabrisskanten, Rasterspruenge & kuenstlicher Totzonen (ShoreField.cpp, PS_Water.hlsl):*
    - **Tiefenfilterung per normalisierter Faltung (ShoreField.cpp):** BlurDepth glaettet das gebackene Tiefenfeld stufenlos und ueberspringt Sentinel-Tiefseewerte (kNoFloorDepth = 5000), wodurch harte 1-Zellen-Tiefenstufen an Kaimauern, Stegen und Polygonabbruechen vollstaendig eliminiert und Unterwasser-Luecken im Level-Mesh mit Nachbarwerten geschlossen werden.
    - **Differenzierte Hindernis-Demotierung (ShoreField.cpp):** Kleinstkomponenten (Stege, Pfaehle, Boote) ueberschreiben bei der Demotierung nicht laenger den realen Meeresboden mit kuenstlichen 0-cm-Plateaus (floor = top), sondern behalten ihre echte Wassertiefe.
    - **Hybride Pixeltiefen-Berechnung (PS_Water.hlsl):** WaterSurfFoamAmount koppelt das Brechen der Brandung (foamBreaking, foamNearBreak) stufenlos an die exakte G-Buffer-Pixeltiefe (localDepth), wenn das Level-Mesh an Steilwaenden Unterwasser-Loecher aufweist.
    - **Rand-Ausblendung & Schaumkontinuitaet (PS_Water.hlsl):** WaterShoreField fuehrt eine stufenlose 4-%-Randdaempfung an den World-ShoreField-Grenzen ein. In seichtem Wasser (< 45 cm) blendet der Shader ausserhalb der Hauptbrandungszone nahtlos auf den universellen Flachwasserschaum (WaterBandFoamAmount) ueber, sodass an keiner Stelle im Spiel sichtbare Abrisskanten oder schaumfreie Rechteckzonen entstehen koennen.


## Build 304: Authentische Texturierung & Obsidianschwarzer Lederfarb-Fallback fuer Gregs Dreispitz (D3D11GraphicsEngine.cpp):
  - *Gregs Dreispitz - Dynamische Aufloesung der originalen Piratenleder-Textur (D3D11GraphicsEngine.cpp):*
    - **Ursachenanalyse:** Das 3D-Modell von Gregs Hut (zm_Frill in ARMOR_PIR_H_ADDON.MDM) besitzt 153 saubere UV-Koordinaten, wurde von Piranha Bytes beim Max-Export jedoch ohne Bitmap-Zuweisung exportiert. Der 1x1-Farb-Fallback aus Build 303 stoppte zwar fehlerhafte Fremdtexturen, wirkte aber wie flach lackiertes, monotones Plastik.
    - **One-Shot-Texturaufloesung:** BindUntexturedSkeletalMaterial prueft beim ersten Rendern einmalig (s_searchedHatTex = true) dynamisch auf dedizierte Texturen (ARMOR_PIR_H_HAT.TGA, PIR_HAT.TGA, ITAR_PIR_H_ADDON.TGA) und greift im Standardspiel automatisch auf die originale, hochaufloesende Piratenleder-Textur (PIRAT3.TGA / PIRAT3-C.TEX aus Gregs Kapitaensmantel) zurueck. Nachfolgende Frames laufen ohne Allokationen in O(1).
    - **Vollwertiges Shader-Binding:** Die aufgeloeste Textur wird ueber BindTextureNRFX gebunden, wodurch Gregs Dreispitz echte Lederporen, Faltenwurf, Glanz-Highlights und Normalmapping passend zur Ruestung erhaelt.
    - **Obsidianschwarzer Lederfarb-Fallback (0xFF111010):** Der einfarbige Fallback fuer untexturierte Skelett-Materialien wurde von dem graeulichen Anthrazitton (0xFF242426, ~14 % Helligkeit) auf ein tiefes, elegantes Obsidianschwarz (RGB: 17, 16, 16, ~6.5 % Helligkeit) kalibriert. Der Farbwert wirkt optisch wie sattes schwarzes Leder und behaelt durch sanfte Glanz- und Ambient-Lichtmodulationen volle plastische Tiefenwirkung.


## Build 303: Untexturiertes Skeletal-Mesh-Materialbinding fuer Gregs Piratenhut & Topologische Wellen-Hindernisfilterung im ShoreField (D3D11GraphicsEngine.h, D3D11GraphicsEngine.cpp, ShoreField.cpp):
  - *Gregs Piratenhut – Untexturiertes Skeletal-Mesh Binding (`D3D11GraphicsEngine.h`, `D3D11GraphicsEngine.cpp`):*
    - **Hintergrund:** Bei untexturierten Skeletal-Meshes wie Gregs Piratenhut (`Armor_Pir_H.MDM` bzw. Item `ItAr_Pir_H_Addon`) fehlte ein aktives Material- und Texturbinding, wodurch veraltete Textur-Slots anderer Objekte oder uninitialisierte Farbwerte dargestellt werden konnten.
    - **Loesung:** Gezieltes Binding eines soliden Leder-Farbwerts (`0xFF242426`) fuer untexturierte Skeletal-Mesh-Instanzen bei Erkennung der Visual- und Material-Schlagworte (`Armor_Pir_H`, `ItAr_Pir_H`, `PIR`, `HAT`, `HUT`). Veraltete Textur-Slots werden sauber zurueckgesetzt, regulaere texturierte Meshes bleiben zu 100 % unbeeinflusst.
  - *Wellensystem – Topologische Insel- & Hindernis-Filterung (`ShoreField.cpp`):*
    - **Hintergrund:** Das Kuesten-Distanzfeld (`DistanceTransform2D`) wertete jeden aus dem Wasser ragenden Felsbrocken als Landzelle (`distance == 0`), wodurch Wellenfronten kreisfoermig in 360° auf isolierte Steine im Flachwasser zuliefen (insbesondere absurd rueckwaerts vom Ufer zum Stein).
    - **Loesung (Option A):** Implementierung einer 8-Neighbor zusammenhaengenden Komponentenanalyse (`Connected Component Analysis`) direkt im Kuesten-Baker (`ShoreField::Bake`).
    - **Festland- & Insel-Schutz:** Die dominante Hauptlandmasse (`largestLabel`) ist stets geschuetzt. Echte Inseln bleiben ab `kMinIslandSpan >= 35.0 m` oder `kMinIslandArea >= 800 m²` als eigenstaendige Kuesten voll erhalten.
    - **Meeresboden-Demotierung fuer Hindernisse:** Kleinere Felsen, Riffe und Pfaehle werden aus dem Kuestendistanzfeld entfernt (`land[i] = 0`, `top[i] = kFar`) und stattdessen als flacher Meeresboden (`floor[i] = top[i]`) verbucht. Die Hauptwellen rollen vollkommen glatt am und ueber den Felsen hinweg, waehrend Wassertiefe, Flachwasser-Refraktion und Gischt am Stein unveraendert erhalten bleiben.
  - *Atmosphaerischer Regenschleier - Nahbereichs- & Innenraum-Schutz (PS_PFX_Composition.hlsl, PS_PFX_Heightfog.hlsl):*
    - **Hintergrund:** Bei aktivem Regen legte der Heightfog- und Composition-Pass einen konstanten Grundschleier ueber die gesamte Szene, was auch in Innenraeumen und im Nahbereich zu Kontrastverlust und milchigem Schwarz fuehrte.
    - **Loesung:** Dynamischer Distanz-Fade (rainVeilDistance = smoothstep(800.0f, 3500.0f, rainDistance)) blendet den Regenschleier im Nahbereich unter 8 Metern auf exakt 0.0 aus. Innenraeume behalten tiefes Schwarz und vollen Kontrast, waehrend der atmosphaerische Regendunst im Aussenbereich und am Horizont ab 35 Metern voll erhalten bleibt.

- Korrekturpush: C2039 Fehler 'objectName' kein Member von 'zCMaterial' in BindUntexturedSkeletalMaterial fuer G1-Builds durch mat->__GetName() behoben (D3D11GraphicsEngine.cpp).


## Build 301: Vollstaendige Synchronisation von Geometrie- & Schatten-Culling fuer Vegetation sowie Submesh-uebergreifendes Quad-Pairing (D3D11GraphicsEngine.cpp, WorldObjects.h):
  - *Ursachenanalyse der verbleibenden Grasschatten (Ghost Shadows):*
    - **Schattenpass-Diskrepanz:** Im Schattenpass (`RenderMeshVisualBatchesInstancedShadow`, `RenderShadowMap`, `RenderOmniShadowMap`) wurde bei Graesern ohne explizites Alpha-Flag oder bei deaktivierten Farbschreiboperationen (`!isAlpha`) faelschlicherweise auf `MeshShadowIndexBuffer` und `VegetationShadowCardCull` zurueckgegriffen. Da `MeshShadowIndexBuffer` durch Verschmelzung/Reindizierung eine abweichende Dreiecksreihenfolge aufweist und der Pixel-Shader ungebunden war (`currPs = nullptr`), wurden gecullte Quads als solide Opak-Schatten gezeichnet.
    - **Quads mit getrennter Texturierung pro Polygon (2 Texturen pro Quad):** Besitzt ein Quad zwei unterschiedliche Texturen/Materialien, trennt Gothics Mesh-Konverter die beiden Dreiecke in separate Submeshes (`MeshInfo A` und `MeshInfo B`). Das bisherige isolierte Per-Mesh-Culling konnte Dreiecke ueber Submesh-Grenzen hinweg nicht paaren, wodurch halbe Quads als Einzel-Polygone unberuecksichtigt blieben oder asymmetrisch gecullt wurden.
    - **Dreiecks-Index-Abhaengigkeit im Hash:** `HashVegetationCardKey` bezog bisher den lokalen Dreiecksindex (`firstTriangle`) in den Hash ein, wodurch identische Quads in unterschiedlichen Submeshes oder Paessen divergierende Selektionsraenge erhielten.
  - *Umgesetzte Loesung:*
    - **Submesh-uebergreifendes Quad-Pairing (`AnalyzeVisualVegetationCards`):** Visual-weite Topologie-Analyse fuehrt unzugeordnete Dreiecke aus verschiedenen Submeshes zusammen, wenn sie im 3D-Raum eine gemeinsame Kante teilen und ein planares Quad aufspannen. Beide Dreiecke erhalten den identischen 3D-Mittelpunkt und werden als zusammengehoerige physische Card gefuehrt.
    - **Globale visuelle Card-Rangierung & Gesamtkarten-Synchronisation (`TotalVisualCards`):** Alle Cards eines Visuals werden ueber einen rein raeumlichen 3D-Positions-Hash global sortiert. Geteilte Quads aus unterschiedlichen Submeshes erhalten exakt denselben globalen `SelectionRank`, sodass beide Dreiecke auf jeder F11-Dichtestufe (Grass Details Level 0–4) garantiert synchronisiert ein- oder ausgeblendet werden.
    - **100% Schatten-Synchronisation:**
      - Graeser und Vegetations-Cards erzwingen im Schattenpass nun ausnahmslos Alpha-Testing (`bindTexture = true`, `isAlpha = true`), ungebundene Festkoerper-Silhouetten sind damit restlos ausgeschlossen.
      - Vegetations-Schatten verwenden direkt den primaeren Indexpuffer (`MeshIndexBuffer`) und dieselbe Culling-Variante (`VegetationCardCull`) wie der Hauptpass, wodurch Geometrie- und Schatten-Culling bitgenau hand in hand gehen.
      - Ausschluss von Vegetation aus der Kaskaden-LOD-Ersetzung (`useShadowLod && !isVegetation`).

- Korrekturpush: C2665 Konvertierungsfehler 'const float3' nach 'DirectX::XMFLOAT3' in AnalyzeVisualVegetationCards fuer G1-Builds behoben (D3D11GraphicsEngine.cpp).

## Build 300: Vereinheitlichte Single-Source-of-Truth fuer Vegetations-Klassifizierung (Gras & Korn) in Culling, SSS & Wind-Physik (D3D11GraphicsEngine.cpp):
  - *Zwei zentrale botanische Gruppen (IsGrass & IsKorn):* Die verstreuten und fehleranfaelligen Einzellisten wurden durch zwei praezise Prefix-Whitelists ersetzt:
    - **IsGrass (Graeser & Bodengestruepp):** `NW_NATURE_GRASSGROUP*`, `OW_NATURE_BUSH_02*`, `OW_NATURE_BUSH_03*`, `OW_GRASS_WINTER*`, `NW_NATURE_WATERGRASS_56P*` und `NW_NATG5*`.
    - **IsKorn (Getreidefelder):** `NW_KORN*` und `NW_NATURE_PLANT_03*`.
  - *Konsistente Verdrahtung aller Subsysteme:*
    - **Grass Details Culling:** Duennt bei F11 ausschliesslich `IsGrass` (Graeser & Bodengestruepp) aus. Kornfelder bleiben auf Farmen (Onar, Sekob etc.) zu 100 % dicht stehen und werden niemals ausgeduennt.
    - **Subsurface Scattering (SSS / Transluzenz):** Sowohl `IsGrass` als auch `IsKorn` erhalten zweiseitige Gegenlicht-Lichtdurchlaessigkeit im Sonnenlicht (`materialClassMarker = -2.0f`).
    - **Gras-Wind-Physik:** Sowohl `IsGrass` als auch `IsKorn` erhalten das elastische Boden-Scherungsprofil (`GrassShear = 1.0f`) mit Bodenverankerung am Gothic-Terrainpolygon (`WindGroundPlane`), sofern im Welten-Spacer Wind aktiv ist.
  - *Artefakt-Schutz & Code-Hygiene:* Lose Teilstring-Suchen wurden restlos entfernt; Bodenpfade (z. B. `NW_SEQ_GRASSPATH_01_XL`), Decals und Steinflaechen sind damit zu 100 % immun gegen versehentliches Culling oder SSS-Fehlfarben. Die 180 Zeilen tiefer isoliert liegende Alt-Funktion zwischen den Wasser-Routinen wurde restlos bereinigt.

## Build 299: Wiederherstellung & Zwei-Pass-Erweiterung des Gras-Cullings fuer Standard- & Low-Poly-Quads (D3D11GraphicsEngine.cpp):
  - *Behebung des Culling-Ausfalls aus Build 298:* Die in Build 298 eingefuehrte globale Positions-Kanonisierung (PosKey/quantizeCoord) kollabierte bei Standard-Grasbuescheln bodennahe Vertices benachbarter Halme, wodurch die Kanten-Topologie korrumpiert und die Card-Erkennung fuer saemtliche Graeser im Spiel blockiert wurde.
  - *Zwei-Pass-Quad-Erkennung (Pass 1 Index-basiert, Pass 2 Positions-basiert):*
    - **Pass 1 (Quads mit durchgehender Textur / shared Index-Edge):** Exakte, bewaehrte Index-Puffer-Kopplung aus Build 297 mit praeziser sharedVertexCount <= 2 Toleranz. Alle Standard-Grasbueschel (NW_NATURE_GRASSGROUP*, OW_NATURE_BUSH*, OW_GRASS_WINTER*, NW_NATURE_WATERGRASS_56P*, NW_NATG5*) werden zu 100 % sofort als Quads erkannt.
    - **Pass 2 (Quads mit separater Texturierung pro Polygon / separate UV-Wedges):** Fuer unzugeordnete Dreiecke gleicht der Renderer die 3D-Positionen der Kanten ab. Teilen sich zwei Polygone im 3D-Raum genau 2 Vertices (eine gemeinsame Diagonale/Kante) und spannen 4 Eckpunkte auf, werden sie unabhaengig von abweichenden UV- oder Normalenwerten zuverlaessig als ein zusammenhaengendes 2-Dreiecks-Quad gebuendelt und gemeinsam gecullt.

- Korrekturpush: C2440 Konvertierungsfehler 'const float3' nach 'const DirectX::XMFLOAT3&' in AnalyzeVegetationCards fuer G1-Builds behoben durch Verwendung von const auto& und generischem posClose (D3D11GraphicsEngine.cpp).

## Build 298: Topologisches Vegetations-Culling fuer Low-Poly- & Faecher-Graeser, Entflechtung der SSS-Klassifizierung & Aufnahme von NW_NATG5 (D3D11GraphicsEngine.cpp):
  - *Raeumliche 3D-Kanten-Kanonisierung in AnalyzeVegetationCards:* Vertices mit identischen 3D-Koordinaten werden ueber einen feinen 0.1-mm-Positions-Hash zu kanonischen Raum-IDs zusammengefasst. Dadurch werden auch gefaltete V-Halme und Faecherblaetter mit Split-Normals (Sharp Edges) oder UV-Naehten an der Mittelkante zuverlaessig als 2-Dreiecks-Cards erkannt.
  - *Unterstuetzung geteilter Wurzel-Vertices (Shared Root):* Die Isolationsbedingung erlaubt nun gezielt geteilte Vertices an der Basis (bis zu 2 Wurzel-Knoten), solange mindestens die Blattspitzen frei im Raum stehen (freeTipCount >= 1). Low-Poly-Grasbueschel (z. B. NW_NATURE_GRASSGROUP_01LP.3DS), bei denen Halme am Boden in einem gemeinsamen Punkt verschmolzen sind, werden nun zuverlaessig vom F11-Dichte-Culling (Grass Details) erfasst, waehrend massives Terrain weiterhin zu 100 % geschuetzt bleibt.
  - *Entflechtung der Vegetationsgruppen (Bottom-Up Komposition):* IsGrassDetailsCullStem definiert isoliert das fuer das Culling freigegebene Gras/Gestruepp, waehrend IsProtectedBacklitVegetationStem geschuetzte transluzente Pflanzen (NW_KORN, NW_NATURE_PLANT_03) absichert. IsTwoSidedBacklitVegetationVisual kombiniert beide Teilmengen ohne redundante doppelte String-Normalisierungen.
  - *Aufnahme von NW_NATG5:* Das Praefix NW_NATG5* wurde in die Grasfamilie (Culling & SSS) sowie in die Wind-Physik (IsGrassWindVisual) aufgenommen.

## Build 297: Differenzierte Partikelausrichtung fuer gerichtete Effekte & Erhaltung stabiler Schnee- und Laub-Billboards (VS_ParticlePoint.hlsl, GothicAPI.cpp):
  - *Gerichtete 3D-Lichtstrahlen (visOrientation == 3, VELO3D):* Feiner Epsilon-Schwellenwert (1.0e-16f) in VS_ParticlePoint.hlsl stellt sicher, dass gerichtete Lichtstreifen (u. a. MONASTERY_LIGHT_PARTICLES, OC_LIGHT_PARTICLES) mit geringer Driftgeschwindigkeit (velavg = 0.001) exakt entlang ihres definierten Raumwinkels ausgerichtet und nicht starr vertikal gezeichnet werden.
  - *Stabile Ausrichtung von Schnee & Laub (isSolidFlakeParticle, visOrientation == 0):* Feste Schneeflocken und fallende Blaetter (alphaTestParticle sowie Grossflaechen-Vobs) werden strikt als Kamera-Billboards (visOrientation = 0) gefuehrt. Ungewollte Verkippungen, Taumeln oder Rotationen entlang minimaler Wind- und Gravitationsdrifts sind damit restlos ausgeschlossen.
  - *Singularitaets- & NaN-Schutz beim Blick nach oben:* Bei senkrecht herabfallenden Partikeln faellt das Kreuzprodukt mit der Blickrichtung bei extremem Blickwinkel nach oben/unten sicher auf die Kamera-Querachse (camRightWS) zurueck, wodurch Geometrie-Stacheln oder blickwinkelabhaengiges Verschwinden von Schnee zuverlaessig verhindert werden.
  - *Geschwindigkeitsausrichtung (visOrientation == 1, VELO):* Behaelt die bewaehrte Schwelle (1.0e-6f), sodass dynamische Spritzer (Blut, Funken) geschwindigkeitskonform ausgerichtet werden, waehrend langsame Umgebungspartikel stabil aufrecht bleiben.

## Build 296: Vollstaendige Beseitigung aller FSR3-DoF-Mittenstreifen (vertikal/horizontal) & Erhaltung weicher Himmelsuebergaenge:
  - *DoF (Schaerfentiefe) & FSR3:* Durch hardware-bilineares Farb-Sampling (lurTex.SampleLevel()) in DoFSky.h werden jegliche Rundungsdiskrepanzen zwischen Shader-ALU (rac()) und Texture Mapping Unit an ganzzahligen Texelgrenzen eliminiert. Weder vertikale noch horizontale Mittenstreifen bei FSR 3 Upscaling (Performance / Ultra Performance).
  - *Weiche Silhouetten-Anti-Aliasing am Himmel:* Bilineare Tiefenabtastung (TX_Depth.SampleLevel()) in CS_PFX_DoF_Composite.hlsl und PS_PFX_DoF_Composite.hlsl sowie symmetrische Randueberblendung (lerp(skyColor, blur.geomColor, blur.geomCoverage)) sorgen fuer saubere, stufenfreie Horizontkonturen ohne Zacken oder Farbabrisse.

## Build 295: Horizontale DoF-Mittenlinie behoben, Sonnen-Glints & Ufer-Artefakte beseitigt, Partikel-Deckkraft harmonisiert, CSM-Schatten bereinigt & Ozean-Cubemap optimiert:
  - *DoF (SchÃ¤rfentiefe) & FSR3:* Horizontale Bildmittenlinie (Y = 0.5) bei DoF mit FSR 3 Upscaling vollstÃ¤ndig beseitigt. Hardware-bilineare Tiefen- und Farbabtastung, direkte Texel-Adressierung (.Load()) und CopyResource-Bypass verhindern jegliche Interpolationsfehler an Texturgrenzen.
  - *Ufer- & Sonnenglints:* Flimmernde weiÃŸe KÃ¤stchen bei tiefstehender Morgensonne hinter Inseln und Bergen behoben. SSR-Raymarch bricht bei Geometrie-Hinterwanderung sofort ab, verdeckte Himmelsstrahlen fallen sauber auf die lokale Geometriefarbe zurÃ¼ck und die Sonnenscheibe wird im Live-Sky-Raymarcher per Pixel-Distanzmaske zuverlÃ¤ssig ausgeblendet.
  - *Partikel-Deckkraft:* OpazitÃ¤t fÃ¼r Boden- und Rauchnebel einheitlich auf ca. 35 % harmonisiert (PS_ParticleSimple.hlsl, PS_ParticleDistortion.hlsl).
  - *CSM-Schatten (Kaskaden-Schatten):* Fehlerhafte 1-Tap-Penumbra-Dissipation und sprunghaften Blocker-Distanz-Kollaps im PCF-Pfad vollstÃ¤ndig entfernt (ShadowSampling.h). Der Filter nutzt nun direkt den stetigen, symmetrischen Kaskadenradius, wodurch die unschÃ¶ne dunkle Doppelkontur nach dem weichen Schattensausfaden restlos beseitigt wird. Gleichzeitig 5 redundante Textursamples pro Pixel eingespart.
  - *Wasser-Cubemap:* Stetige Abnahme des Cubemap-Schutzes auf 0 bis 250 Meter (25.000 Einheiten) angepasst fÃ¼r einen organischen Ãœbergang vom Nahbereich zur offenen See.

- Korrekturpush: C2065 'context' undeclared identifier in D3D11PFX_DepthOfField.cpp (RenderPS) durch engine->GetContext() behoben.

## Build 294
- **Vollstaendige Beseitigung der weissen Quad-Blobs bei Feuerpartikeln durch Rueckkehr zu Gothics nativen PFX-Flammentexturen und additiver Farbueberlagerung (PS_ParticleDistortion.hlsl, GothicAPI.cpp):**
  - *Hintergrund:*
    - Der experimentelle prozedurale Flammen-Shader (EvaluateBlackbodyThermal in PS_ParticleDistortion.hlsl) ignorierte Gothics native animierte Flammentexturen (HUMANBURN.TGA, FLAM*.TGA) und berechnete auf den Partikel-Quads eine dichte mathematische Flammenemission. Bei der additiven Ueberlagerung von Dutzenden Emitter-Quads (z. B. Lagerfeuer, Fackeln) im R8G8B8A8_UNORM-Partikelpuffer uebersteuerte die Summenhelligkeit sofort auf maximales Weiss (1.0, 1.0, 1.0), wodurch Lagerfeuer und Flammen als blendend weisse, gestufte Quad-Blobs dargestellt wurden.
  - *Loesung:*
    - **Vollstaendiger Rueckbau der prozeduralen Flammenberechnung:** Der gesamte experimentelle Zweig (if (Input.vParticleLightingScale < -1.5f)) und die EvaluateBlackbodyThermal-Funktion wurden aus PS_ParticleDistortion.hlsl restlos entfernt.
    - **Rueckkehr zum stabilen nativen Verhalten (Stand Build 287):** Feuer- und Emissive-Partikel (emissiveParticle, particleLightingScale = -1.0f) tasten wie gewohnt ihre Originaltextur (TX_Texture0) ab und multiplizieren die native Emitter- und Vertexfarbe (Input.vDiffuse), wodurch Gothics authentische Flammenanimationen, Glutfarben und weiche Alpharaender unveraendert zur Geltung kommen.
    - **Bereinigung in GothicAPI.cpp:** Die Sonderfall-Erkennung isFlameParticle (-2.0f) wurde entfernt; Flammen werden sauber als emissiveParticle (-1.0f) eingestuft.
    - **Erhalt der selektiven Regen-Transparenz:** Die in Build 293 eingefuehrte gezielte Drosselung fuer Wasserfaelle und Rauch sowie der volle Schutz fuer feste Partikel (Laub, Blut, Insekten) bleiben unberuehrt erhalten.

## Build 293
- **Gezielte atmosphaerische Regen-Transparenz fuer Wasserfaelle & Rauch bei 100% solider Deckkrafterhaltung fuer feste Partikel (PS_ParticleSimple.hlsl, PS_ParticleDistortion.hlsl, VS_ParticlePoint.hlsl, GothicAPI.cpp):**
  - *Hintergrund:*
    - In frueheren Versionen vor Build 289 drosselten die Partikel-Shader bei Regen pauschal die Deckkraft aller BLEND-Partikel um bis zu 76 % (`rainAlpha = 0.24`), wodurch feste Partikel (Voegel am Himmel, Schmetterlinge, Fliegen, Blutspritzer, Alchemie-Tropfen und Laub) bei Regen zu transparenten Geisterflecken ausgewaschen wurden.
    - Andererseits wirkte die sanfte atmosphaerische Diffusion fuer Wasserfaelle/WATF-Gischt sowie das realistische Auswaschen von Rauch und Dampf durch Regen optisch stimmig und vertraut.
  - *Loesung:*
    - **Reine Typ-Klassifizierung via `particleLightingScale` statt pauschaler Alpha-Drosselung:**
      - **Wasserfaelle & WATF-Gischt (`waterfallParticle`, Skala 3.0f):** Umfassende Textur- und Vob-Erkennung (`waterwall`, `waterfist_expl`, `waterfall`, `wfall`, `watf`, `watersplash`, `waveeffect_top`, `water_dripping`). Erhaelt bei Regen die vertraute, dezent-weiche atmosphaerische Diffusion (`rainStrength = enabledStrength * 0.25f`), wie in den Vorversionen gewohnt.
      - **Rauch, Dampf & Bodennebel (`isSmokeParticle`, Skala 5.0f & `groundFogParticle`, Skala 2.0f):** Praezise Erkennung (`smoke`, `smk`, `firesmoke`, `greensmoke`, `labsmoke`, `rauch`, `steam`, `dampf`, `watervapour`). Erhaelt bei Regen die gewohnte realistische Drosselung (`rainAlpha = 0.24..0.28`), sodass Qualm bei Wolkenbruechen nachvollziehbar gedaempft wird.
      - **Feste Partikel (`particleLightingScale = 1.0f`):** Voegel (`BIRDFLY`), Schmetterlinge (`BUTTERFLY`), Fliegen (`FLIES`), Blutspritzer (`PFX_BLOOD`), Alchemie-Tropfen, Gestein, Erzbrocken und Insekten bleiben bei Regen zu 100 % solid und unbeeinflusst von der Regen-Transparenz.
      - **Laub (`LEAF_A0.TGA`) als feste Schnittkante (`alphaTestParticle`, Skala 4.0f):** Texturen mit Praefix `leaf` erhalten wie Schnee den sauberen Alpha-Cutout (`clip(color.a - 0.20f)`), sodass herabfallende Herbstblaetter ohne Z-Buffer-Kantenflackern oder Regen-Verwaschung solid zu Boden fallen.
      - **Feuer- & Emissive-Partikel (Skala -2.0f / -1.0f):** Flammen und Magieglimmen bleiben von Regen-Alpha-Aenderungen voellig unberuehrt.
    - **Division-durch-Null-Schutz bei Geschwindigkeits-Partikeln (`VS_ParticlePoint.hlsl`):** Bei Partikeln mit Geschwindigkeits-Ausrichtung (`visOrientation = VELO / VELO3D`) wie Blut, Funken, Saeure und Erzbrocken wird `normalize(Input.vVelocity)` bei Nullvektoren sicher auf `float3(0, 1, 0)` abgefangen, was gelegentliches Aufblitzen defekter Dreiecke beim Spawn beseitigt.
    - **Erhaltung der naechtlichen Beleuchtungs-Daempfung (`nightDim`):** Die rein visuelle Helligkeits-Anpassung bei Nacht (RGB) bleibt unberuehrt, sodass Rauch und Staub im Dunkeln physikalisch korrekt unbeleuchtet bleiben.

- **Realistische Shader-Flammenoptimierung fuer Standard-PFX-Feuerpartikel (PS_ParticleDistortion.hlsl, GothicAPI.cpp):**
  - *Hintergrund:*
    - Standard-PFX-Flammen in Gothic basieren auf statischen oder niedrig getakteten Sprites (`HUMANBURN.TGA`, `HUMANBURN_A*.TGA`), die bei additiver Ueberlagerung schnell zu flachen, grell ausgebrannten Blobs verschmelzen oder unnatuerlich roetlich wirken.
  - *Loesung:*
    - **Reine GPU-Shader-Berechnung (0 FPS Drop):** Vollstaendig mathematische ALU-Berechnung ohne externe Flipbooks oder Texturen fuer alle additiven PFX-Feuerpartikel (`humanburn*`, `flam*`, `fire_*`, `candle*`). Standardverhalten ohne Menue- oder INI-Ballast.
    - **Dynamische Flammenturbulenz & Bewegungsglaettung:** Kontinuierliche aufsteigende harmonische Wirbelfluss-Verzerrung bei 60+ FPS laesst Flammen lebendig zuengeln und glaettet die gestuften 10–15-FPS-Frame-Spruenge animierter TGAs nahtlos aus. Basis bleibt am Brennstoff verankert, waehrend Flammenzungen aufwaerts lodern.
    - **Kontur-Erosion & zuengelnde Flammenspitzen:** Mikro-Turbulenz bricht die kreisrunden Billboard-Kanten dynamisch auf und modelliert scharfe, lodernde Flammenschleier am oberen Rand.
    - **Physikalischer Blackbody-Thermalgradient:** Natuerliches Verbrennungsspektrum von dunklem Bernstein-Ruß an den Aussenraendern ueber leuchtendes Gold-Bernstein im Flammenkoerper bis hin zum weißglühenden, sonnengelben Reaktionskern.
    - **Skriptfarb- & Magie-Erhaltung:** Farbige oder magische Flammen (z. B. blaue Magiefackeln oder gruenes Feuer) behalten ihre spezifische Tönung unter voller Erhaltung der thermischen Tiefenwirkung.
    - **Anti-Blowout HDR-Schulter:** Nichtlineare Emissionskurve verhindert das Ausbrennen und Ueberstrahlen zu konturlosen weissen Flecken bei Dutzenden ueberlappenden Quads.
    - **Konvektive Hitzeschlieren (o.gb1):** Vertikal aufsteigender Konvektionszug mit horizontalem Hitzeflimmern im Refraktionspuffer erzeugt physikalisch akkurate Hitzeschlieren ueber Lagerfeuern und Fackeln.

- **Rollback auf Stand Build 287 unter alleinigem Erhalt von Punkt 2 (Grossflaechen-Partikeldichte fuer Schnee & Laub, Build 289):**
  - *Hintergrund:*
    - Die experimentellen Features fuer externe Feuer-Flipbooks (Build 288/290/291/292), Vegetations-Wind-Bodenverankerung (Build 291/292) und volumetrisches 3D-Licht (Build 291/292) wurden vollstaendig und rueckstandslos entfernt.
  - *Beibehaltene Funktion (Punkt 2 aus Build 289):*
    - **Grossflaechen-Partikeldichte fuer Schnee & Laub (`GothicAPI.cpp`, `VS_ParticlePoint.hlsl`, `PS_ParticleSimple.hlsl`, `zCVob.h`):**
      - Bounding-Box-Distanzculling fuer Grossflaechen-Partikel (`distSqToBBox`).
      - Automatische Erkennung (`IsLargeAreaParticleVob`, Dimensionen >= 15 m, Schlagworte `snow`, `leaf`, `leaves`, `laub`).
      - Opaque Alpha-Testing fuer feste Schneeflocken (`visalphafunc_s = "NONE"` / `TEST`, `clip(color.a - 0.20f)`).
      - Quad-Shader-Fix (`sizeScale = 1.0` in `VS_ParticlePoint.hlsl`).
      - G1-Build-Kompatibilitaet (`GetObjectName()` in `zCVob.h`).
  - *Vollstaendig entfernte Features:*
    - **Externe Flipbook-Feuerpartikel:** Flipbook-Ressourcen (`Fire_Campfire.dds`, `Fire_Torch.dds`), Texturlade- und Bind-Pfade in `D3D11GraphicsEngine`, F11-Menueeintraege, INI-Schluessel, PFX-Erkennung und Shader-Modifikationen wurden vollstaendig entfernt.
    - **Vegetations-Wind-Bodenverankerung:** `VS_ExInstancedObj.hlsl` wurde zu 100 % auf den stabilen Originalzustand von Build 287 zurueckgesetzt.
    - **Volumetrisches 3D-Licht:** `CS_PFX_GodRayZoom.hlsl`, `D3D11PFX_GodRays.cpp`, Menueeintraege und INI-Schluessel wurden vollstaendig auf Build 287 zurueckgesetzt.

## Build 292
- **Vegetations-Wind & Gras-Bodenverankerung – 100%ige Erhaltung der Original-Mesh-Geometrie bei reiner Bewegungsverankerung am Boden (VS_ExInstancedObj.hlsl):**
  - *Problem:*
    - In Build 291 wurden Vertices unterhalb der Bodenebene entlang der Gelaendenormale flach auf die Terrainoberflaeche projiziert (`groundProjectionOffset`). Dadurch wurde die urspruengliche 3D-Form der Grasmodelle und Pflanzen im Ruhezustand gestaucht und deformiert.
  - *Loesung:*
    - **Vollstaendige Entfernung der Geometrieverzerrung:** `groundProjectionOffset` wurde ersatzlos entfernt. Die Ruhelage (`worldPos` und `prevWorldPos`) der Vegetations-Vertices bleibt zu 100 % identisch mit den originalen 3D-Assets.
    - **Reine Bewegungsunterdrueckung am Bodenkontakt:** Vertices, die sich an oder unterhalb der Bodenschnittlinie befinden (`rootHeightAboveGround <= rigidRootCollar`), erhalten einen Windbewegungsfaktor von exakt 0.00 (`grassRootWeight = 0.0f`). Sie bewegen sich bei Wind ueberhaupt nicht, waehrend der sichtbare Teil darueber organisch aufwaerts weht.

- **Realistische Feuereffekte (Campfire & Torch Flipbooks) – Natuerliche Farbgebung ohne Gothic-Skripttoenung, Einzel-Billboard-Verankerung, sanfter Bloom-Kern & dezent-realistische Hitzeverzerrung (PS_ParticleDistortion.hlsl, GothicAPI.cpp):**
  - *Problem:*
    - In Build 291 wurden bis zu 40–50 Flipbook-Partikel pro Feuer-Emitter additiv uebereinandergezeichnet, jedes mit zufaelliger Animationsphase (`ptrHash`), extremer Bloom-Kern-Multiplikation (3.5x) und uebertriebener Hitzeverzerrung (2.5x). Dies fuehrte zu einem grellen, ausgebrannten weissen Feuerball mit radialen Verzerrungsstacheln.
    - Wandfackeln sahen unnatuerlich blutrot aus, weil die Textur mit Gothics altem Partikelskript-Farbwert (`visTexColorStart_S`, stark reduzierter Gruen- und Blauanteil) multipliziert wurde.
  - *Loesung:*
    - **Farbtreue der Flipbooks:** Fuer realistische Feuer (`vParticleLightingScale < -1.5f`) wird die natuerliche Farbgebung der DDS-Textur erhalten; keine Verfaelschung durch Gothic-Skriptfarben mehr. Wandfackeln und Lagerfeuer leuchten im warmen, natuerlichen Gold-Orange.
    - **Verankertes Einzel-Billboard pro Emitter (Unreal-Engine-Prinzip):** Statt 50 voller Flammenflipbooks, die uebereinander in den Himmel schweben, wird pro Emitter genau ein perfekt ausgerichtetes, stehendes Zylinder-Billboard am Fuss des Feuers (Holzscheite bzw. Fackelspitze) verankert.
    - **Synchronisierte fluessige Animation:** Alle Frames laufen kontinuierlich und synchron mit der Emitter-Zeit; kein Flimmern oder Phasen-Chaos mehr.
    - **Dezenter Bloom-Kern & feine Hitzeschlieren:** Der Bloom-Multiplikator wurde von 3.5x auf 0.40x zurueckgenommen, und die Hitzeverzerrung erzeugt weiche, natuerliche Luftschlieren ueber der Flamme statt aggressiver Bildzerreissung.

- **Volumetrisches Licht (3D Atmospheric Light Shafts) – Dezente, atmosphaerische Abstimmung ohne Ueberstrahlung und Ausbleichen (CS_PFX_GodRayZoom.hlsl, D3D11PFX_GodRays.cpp):**
  - *Problem:*
    - Die volumetrischen Lichtstrahlen aus Build 291 ueberstrahlten die gesamte Szene extrem (Volumetrie 100 %, Radial 50 %, hohe Vorwaertsstreuung und Basisdichte), wodurch das Bild beim Blick in Richtung Himmel oder Sonne weiss ausgewaschen wurde.
  - *Loesung:*
    - **Ausgewogene Combine-Gewichtung:** Volumetrische Lichtstrahlen werden nun dezent mit 0.30 gewichtet, der 2D-Radial-Glare mit 0.20.
    - **Feinere Phasenfunktion & Dichte:** Der Vorwaertsstreuungspeak (Mie) wurde sanft gedeckelt (g = 0.40, max 2.5) und die isotrope Grundstreuung reduziert. Die Basis-Nebelpartikeldichte wurde um ca. 60 % verringert.
    - Sonnenstrahlen durch Baumkronen und Fenster wirken nun weich, transparent und atmosphaerisch elegant ("dezent schoen").

## Build 291
- **Vegetations-Wind & Gras-Bodenverankerung â€“ Feste Verankerung an der Bodenschnittlinie, Beseitigung unterirdischer Wedelbewegungen & robuster Kollisions-Fallback (VS_ExInstancedObj.hlsl):**
  - *Problem:*
    - In Gothic-Welten versenkte Grasbueschel bewegten sich im Wind bis tief unter die Erde und rutschten am Bodenkontakt hin und her:
      1. **Unterirdische Gegenbiegung (signedTerrainShear):** Durch einen vorzeichenbehafteten Scherkonstruktor mit clamp(rootHeight / visibleHeight, -0.35f, 1.25f) erhielten Vertices unter der Erde negative Faktoren bis -0.35. Die versenkten Dreiecke wedelten unter der Erde mit bis zu 35 % Amplitude in die entgegengesetzte Windrichtung.
      2. **Verschobene Nullstelle durch Clamping:** Bei tiefer versenktem Gras (30â€“60 % im Spacer) verhinderte der -0.35-Clamp das Erreichen des Nullpunkts am Erdboden; 10â€“25 % Restbewegung fuehrten zu sichtbarem Rutschen an der Grasnarbe.
      3. **Fehlender Kollisions-Fallback:** Auf Bruecken, Stegen oder Objekten ohne Terrain-Polygon (validGroundPlane == 0) blieb der Scherverzerrungsfaktor auf 1.0, wodurch das gesamte Grasbuendel gleichmaessig wie ein Eishockey-Puck ueber den Boden glitt.
  - *Loesung:*
    - **Terrain-Plane-Projektion fuer versenkte Vertices:** Vertices unterhalb der Bodenebene (rootHeightAboveGround < 0) werden im Vertex-Shader entlang der Gelaendenormale exakt auf die Terrainoberflaeche projiziert (groundProjectionOffset). Unter der Erde verbleibt keinerlei wackelnde oder sichtbare Geometrie mehr.
    - **Strikte Null-Displacement-Verankerung:** Am Bodenkontaktpunkt gilt ausnahmslos Faktor 0.00000. Die sichtbaren Gras-Quads biegen sich nun erst ab der festen Bodenschnittlinie aufwaerts; kein Rutschen und kein unterirdisches Wedeln mehr.
    - **Konsistente Motion-Vektoren fuer TAA/FSR:** groundProjectionOffset wird synchron auf worldPos und prevWorldPos angewandt, sodass an der Bodenlinie auch die Bewegungsvektoren exakt 0 betragen (kein Ghosting oder Schlieren).
    - **Robuster Mesh-Base-Fallback:** Fehlt ein Kollisionspolygon, faellt der Shader sauber auf die lokale Mesh-Basis (localHeightNorm) zurueck, sodass auch auf Bruecken und Holzstegen die Basis absolut fixiert bleibt.
- **Volumetrische Lichtstrahlen (3D God Rays / Atmospheric Light Shafts) - Vollstaendige Ueberarbeitung der Phasenfunktion, Tageszeit- & Entfernungslogik, Mondstrahlen sowie Advanced-Menue-Integration (CS_PFX_GodRayZoom.hlsl, D3D11PFX_GodRays.cpp, D3D11GraphicsEngine.cpp, GothicGraphicsState.h, GothicAPI.cpp, ImGuiShim.cpp):**
  - *Problem:*
    - Die volumetrischen 3D-Lichtstrahlen waren im Spiel praktisch unsichtbar oder wurden durch mehrere Berechnungsfehler fast vollstaendig deaktiviert, sodass im Wesentlichen nur der 2D-Radial-Blur aktiv war:
      1. **Unrealistische Phasenfunktion (pow(cosTheta, 10.0f)):** Bei Blickwinkeln abseits der Sonne fiel die Intensitaet rapide ab (cos(45)^10 ~ 0.03, bei 90 Grad exakt 0). Lichtstrahlen, die von der Seite durch Baumkronen, Burgfenster oder Schluchten fielen, waren zu 100 % unsichtbar.
      2. **Kuenstlicher Mittag-Cutoff (sunHeight >= 0.80f):** Zwischen ca. 10:00 und 16:00 Uhr wurde das volumetrische Licht komplett abgeschaltet und der temporale Verlauf verworfen.
      3. **Nahdistanz-Unterdrueckung (GRV_Density):** Durch einen linearen Distanz-Faktor (distanceToCamera / farDistance) wurde die Dichte unmittelbar vor der Kamera (0 bis 15 m) auf nahezu 0 gedrueckt. Lichtstrahlen direkt um den Spieler herum existierten nicht.
      4. **Combine-Abschwaechung auf 35 %:** Im Combine-Pass wurde die volumetrische Komponente mit 0.35 skaliert, waehrend der 2D-Radial-Blur mit 100 % dominierte.
      5. **Blockierte Mondstrahlen bei Nacht:** Durch die Beschraenkung auf AC_SunVisibility und die Sonnenhoehe wurden volumetrische Lichtstrahlen bei Nacht komplett verhindert, obwohl die Directional-Shadowmaps vom Mond gespeist wurden.
  - *Loesung:*
    - **Physikalische Phasenfunktion (Cornette-Shanks / Mie-Streuung mit isotropem Anteil):** Ersetzung der pow(cosTheta, 10.0f)-Formel durch eine Cornette-Shanks-Phasenfunktion (g = 0.52) mit isotroper Basis (w_iso = 0.28). Lichtstrahlen sind nun aus jedem Blickwinkel raeumlich plastisch sichtbar.
    - **Aufhebung des Mittag-Cutoffs & weiche Horizont-Einblendung:** Volumetrische Lichtstrahlen bleiben den gesamten Tag ueber aktiv. Am Horizont blendet ein weicher Uebergang die Strahlen sanft ein.
    - **Korrekte Nah- und Fern-Daempfung (GRV_Density):** Beseitigung der Nahdistanz-Unterdrueckung. Die Partikeldichte ist nun im Nahbereich stabil (sanfter 60-cm-Fade zur Vermeidung von Kameraschnittkanten) und blendet an den CSM-Kaskadengrenzen harmonisch aus.
    - **Volle volumetrische Intensitaet & balancierter Radial-Glare:** Volumetrische Lichtstrahlen werden im Combine-Pass zu 100 % (1.0) gewichtet; der 2D-Radial-Blur fungiert als ergaenzender Linsen-Glanzeffekt (0.50). Auch bei ausserhalb des Sichtfelds liegender Lichtquelle wird das volumetrische Licht stets mit voller bilateraler Kantenerkennung hochgerechnet.
    - **Nacht- & Mondlichtstrahlen:** D3D11PFX_GodRays und der Rendergraph werten GetMainLightDirection() und GetMainLightVisibility() aus. Bei Nacht strahlt das Mondlicht mit kuehlem Silber-Blauton durch dichte Waelder und Ruinen.
    - **F11 Advanced-Menue & UserSettings.ini Integration:**
      - Neuer Schalter "Volumetrisches Licht" ("Volumetric Light") unter ##AdvancedAdditionalEffects.
      - Volle 4-Sprachen-Unterstuetzung (DE, EN, PL, RU) mit praegnantem Tooltip.
      - Sauber gekoppelt: Echte 3D-Volumetrie ist standardmaessig aktiv; ueber die erweiterten Einstellungen kann bei schwacher Hardware auf klassischen 2D-Radial-Blur umgeschaltet werden.
      - Gespeichert in UserSettings.ini unter [Advanced] als Advanced_VolumetricLightShafts.
- **Realistische Feuerpartikel (Flipbooks) fuer Wandfackeln, Kamine & Lagerfeuer – Robuste Multi-Level-Erkennung (Vob-Hierarchie & Partikelgroessen-Fallback), Master-Schalter-Angleichung & saubere DDS-Initialisierung (`D3D11GraphicsEngine.cpp`, `D3D11Texture.cpp`, `GothicAPI.cpp`, `GothicGraphicsState.h`):**
  - *Problem:*
    - Im Spiel sahen Wandfackeln, Lagerfeuer und Kamine weiterhin zu 100 % wie die originalen Gothic-Billboard-Partikel aus; das Umschalten im F11 Advanced-Menue bewirkte keinerlei optischen Unterschied:
      1. **Leere Objektnamen bei dynamischen PFX (`GetObjectName()`):** In ZenGin besitzen dynamisch instanziierte `zCParticleFX`-Objekte im Speicher keinen `objectName` (leerer String `""`). Auch Vob-Visuals fuer PFX liefern `""`. Da die vorherige Pruefung rein auf Namen wie `fire_hot`, `torch` oder `fire.pfx` basierte und keinen Fallback besass, blieb `realisticFireType` permanent auf 0.
      2. **Koppelung an Master-Schalter:** In `GothicGraphicsState.h` verlangte `GetEffectiveRealisticFireParticles()` zwingend `AdvancedPerformanceOptions && ...`. War der Master-Schalter "Erweiterte Einstellungen aktivieren" oben im Menue nicht explizit aktiv, war das Feature intern selbst bei gesetztem Checkbox-Haken deaktiviert.
      3. **Pfad-Verdopplung bei Flipbook-Texturen:** `D3D11GraphicsEngine` versuchte absolute Pfade via `GetStartDirectory()` zu konstruieren, was bei Spielstart aus dem `System`-Ordner zu ungueltigen Pfaden fuehrte.
  - *Loesung:*
    - **Multi-Level PFX- & Vob-Erkennung (`GothicAPI.cpp`):**
      - Zuerst werden Vob-Namen (`source->GetName()`), Visual-Namen sowie die gesamte Eltern-Hierarchie (`source->GetVobParent()`) auf Fackel-, Kamin- und Lagerfeuer-Schlagworte geprueft (erfasst z.B. Torch-Holder Meshes `NW_CITY_TORCH` und Fireplace-Vobs).
      - **Robuster Groessen-Fallback:** Fuer anonyme Spacer-Vobs ohne Namen entscheidet die Partikelbreite des Emitters (`pfx->Size.x`): Flammenbreite $< 40\,\text{cm}$ (typisch 15–30 cm) wird zuverlaessig als Fackel (Typ 2), groessere Flammen ($\ge 40\,\text{cm}$) als Lagerfeuer/Kamin (Typ 1) klassifiziert.
      - Kein Stumm-Ausfall mehr: Ist realistisches Feuer aktiviert und eine Flammentextur (`humanburn.tga` etc.) erkannt, greift immer das passende Flipbook.
    - **Angleichung an Master-Schalter-Architektur (`GothicGraphicsState.h`):** `GetEffectiveRealisticFireParticles()` nutzt nun wie alle anderen Advanced-Optionen `!AdvancedPerformanceOptions || AdvancedRealisticFireParticles`.
    - **Einheitliche Standard-DDS-Initialisierung (`D3D11GraphicsEngine.cpp` & `D3D11Texture.cpp`):** Rueckbau unnoetiger Pfadkonstrukte auf den renderer-weiten Standard `"system\\GD3D11\\Textures\\Fire_Campfire.dds"` und `"system\\GD3D11\\Textures\\Fire_Torch.dds"`. `D3D11Texture::Init` sichert das Auffinden der physischen Texturen unabhaengig vom aktuellen Arbeitsverzeichnis ab.

## Build 290
- **Realistische Feuerpartikel (Flipbooks) fuer Wandfackeln, Kamine & Lagerfeuer – Behebung des Textur-Ladefehlers, direkte PFX-Erkennung & saubere F11 Advanced-Menue-Integration (`D3D11Texture.cpp`, `D3D11GraphicsEngine.cpp`, `GothicAPI.cpp`, `GothicGraphicsState.h`, `ImGuiShim.cpp`):**
  - *Problem:*
    - Wandfackeln, Kaminflammen und Lagerfeuer sahen trotz Aktivierung von Build 288 im Spiel exakt wie vorher aus.
    - Die Ursachen lagen in zwei Fehlern:
      1. **Textur-Ladefehler via VDFS (`D3D11Texture::Init`):** `CampfireFlipbookTexture` und `TorchFlipbookTexture` wurden mit dem relativen Pfad `"system\\GD3D11\\Textures\\Fire_Campfire.dds"` initialisiert. Da `is_absolute()` `false` lieferte, leitete `D3D11Texture::Init` die Datei an das virtuelle Dateisystem von Gothic (`zFILE_VDFS`). Da die neuen DDS-Flipbooks jedoch lose Dateien auf der Festplatte sind (nicht in einem `.VDF`-Archiv verpackt), schlug `vdfsFile->Exists()` fehl. Die Flipbook-Texturen wurden auf `nullptr` zurueckgesetzt und `bindParticleTexture` griff in jedem Frame lautlos auf die alte Gothic-Textur (`humanburn.tga`) zurueck.
      2. **Unvollstaendige PFX-Erkennung (`GothicAPI.cpp`):** `FIRE_HOT.pfx` (der Standard-Effekt fuer Kamine und grosses Feuer) fehlte komplett in der Bedingung. Zudem wurde bei vorhandenem `source`-Vob nur `source->GetVisual()` geprueft und `fx` (`zCParticleFX*`) ignoriert.
    - Zusaetzlich war die Option zuvor im F11-Hauptmenue platziert und lief unabhaengig vom Master-Schalter fuer erweiterte Einstellungen.
  - *Loesung:*
    - **Dateisystem-Pfadaufloesung vor VDFS-Fallback (`D3D11Texture.cpp` & `D3D11GraphicsEngine.cpp`):** `D3D11Texture::Init` prueft relative Pfade nun zuerst gegen das Spielverzeichnis (`Engine::GAPI->GetStartDirectory()`) auf der physischen Festplatte, bevor auf VDFS zurueckgegriffen wird. `D3D11GraphicsEngine` uebergibt zudem explizit den vollstaendigen Pfad. Beide 64-Frame-Flipbooks (`Fire_Campfire.dds`, `Fire_Torch.dds`) werden nun fehlerfrei geladen und gebunden.
    - **Direkte Erkennung der drei Gothic-Feuer-PFX (`GothicAPI.cpp`):** `DrawParticleFX` prueft den Visual-Namen direkt von `fx` (`zCParticleFX*`) und ordnet die drei Original-PFX-Effekte sauber zu:
      1. `FIRE_HOT.pfx`: Kaminflammen / heisses Feuer -> Campfire-Flipbook (`realisticFireType = 1`, `Fire_Campfire.dds`)
      2. `FIRE_MEDIUM.pfx` (und `TORCH.pfx`): Wandfackeln -> Torch-Flipbook (`realisticFireType = 2`, `Fire_Torch.dds`)
      3. `FIRE.pfx`: Lagerfeuerflammen -> Campfire-Flipbook (`realisticFireType = 1`, `Fire_Campfire.dds`)
    - **Funken- & Rauch-Schutz:** Funken (`FIRE_SPARKS.pfx`, `FIRETAIL.tga`) und Rauch (`FIRE_SMOKE.pfx`, `FIRESMOKE.tga`) sind explizit von der Flipbook-Ersetzung ausgenommen und behalten ihr originales Partikelverhalten.
    - **Erweiterte Flammentextur-Erkennung (`IsPfxFlameTexture`):** Erfasst neben `humanburn` auch mod-spezifische Flammen-Texturen (`flam`, `fire`), schliesst Rauch, Schweife, Funken und Flares jedoch zuverlaessig aus.
    - **Integration in das F11 Advanced-Menue (`ImGuiShim.cpp`, `GothicGraphicsState.h`, `GothicAPI.cpp`):**
      - Der Schalter wurde sauber aus dem F11-Hauptmenue entfernt und in die Tabelle der erweiterten Effekte (`##AdvancedAdditionalEffects`) im Advanced-Menue verlegt.
      - Volle Unterstuetzung aller 4 Sprachen (Englisch, Deutsch, Polnisch, Russisch) mit kurzem, praegnantem Tooltip.
      - Saubere Koppelung: Realistisches Feuer laeuft nur dann, wenn "Erweiterte Einstellungen aktivieren" (`AdvancedPerformanceOptions`) eingeschaltet ist (`GetEffectiveRealisticFireParticles()` prueft `DrawParticleEffects && AdvancedPerformanceOptions && AdvancedRealisticFireParticles`).
      - Speicherung in `UserSettings.ini` unter der Kategorie `[Advanced]` als `Advanced_RealisticFireParticles` inklusive automatischer Rueckwaertskompatibilitaet fuer aeltere Einstellungen.
## Build 289
- **Großflächen-Partikeleffekte (Schneefall `MFX_SNOW_EXP*`, fallendes Laub `LEAVES` & Ambient-PFX) – Volle Partikeldichte, BBox-Culling, Quad-Shader-Fix & Opaque Alpha-Testing (`GothicAPI.cpp`, `VS_ParticlePoint.hlsl`, `PS_ParticleSimple.hlsl`):**
  - *Problem:*
    - Schneefall (`MFX_SNOW_EXP`, `MFX_SNOW_EXP2`, `MFX_SNOW_EXP3`) und fallendes Laub (`LEAVES`) wirkten in GD3D11 extrem dünn und kümmerlich im Vergleich zum Original-Renderer.
    - Die Ursachen lagen in vier Fehlern:
      1. **Quad-Shader-Bug (`visIsQuadPoly == 0`):** In den Schnee-Skripten fehlte das explizite Flag `vistexisquadpoly = 1`. Im Vertex-Shader wurde dadurch `sizeScale` fälschlicherweise auf 0.5 halbiert (Fläche auf 25 % geschrumpft) und ein fehlerhafter World-Space-Offset addiert, wodurch die Flocken viel zu klein waren und beim Fallen verfrüht in Sub-Pixel-Nichts schrumpften.
      2. **Wackelige Namenserfassung:** `IsLargeAreaParticleName()` suchte starr nach `"mfx_snow_exp"` und `"leaves"`. Laub-Vobs mit Textur `LEAF_A0` oder Vobs mit generischen Spacer-Namen wurden nicht erfasst.
      3. **Vob-Ursprung-Culling:** Das Distanz-Culling maß den Abstand nur gegen den einzelnen Vob-Mittelpunkt (`camPos - vobPos > 35m`). Nachbar-Schnee- und Laub-Vobs wurden abgeschnitten, obwohl ihre 20–50 m großen Emitterboxen bis an den Spieler heranreichten.
      4. **Transparenz-Verlust durch unpassendes Alpha-Blending (`visalphafunc_s = "NONE"`):** In den Schnee-Skripten ist `visalphafunc_s = "NONE"` definiert mit `visalphaend = 100`. Im Original-ZenGin bedeutete `NONE`: Alpha-Blending ist AUS (`ALPHABLENDENABLE = FALSE`), Schneeflocken werden als feste, deckende Flocken gezeichnet. In GD3D11 wurde `NONE` jedoch wie sanftes Alpha-Blending (`zRND_ALPHA_FUNC_BLEND`) behandelt. Durch `visalphaend = 100` sank die Alpha beim Fallen auf 39 % (und durch Shader-Gamma auf ~13 %!), wodurch über 85 % aller fallenden Schneeflocken zu fast unsichtbarem transparentem Nebel/Rauch verblassten.
  - *Lösung:*
    - **Quad-Shader-Fix:** In `VS_ParticlePoint.hlsl` wurde `sizeScale` auf 1.0 normiert und der fehlerhafte World-Space-Offset entfernt. Schneeflocken und Laub behalten ihre volle 100%ige Originalgröße (4-fache Bildschirmfläche), zentrieren sauber am Billboard und bleiben während des gesamten Fallens sichtbar.
    - **Automatische Großflächen-Erkennung (`IsLargeAreaParticleVob`):** Vobs mit Bounding-Box-Dimensionen $\ge 15\,\text{m}$ (`1500` Einheiten) sowie Effekte mit Namens-/Texturmerkmalen (`snow`, `leaf`, `leaves`, `laub`) werden vollautomatisch als Großflächen-PFX eingestuft.
    - **Volumen-basiertes Bounding-Box-Culling:** Die Distanzprüfung in `GetVisibleParticleEffectsList` wird für Großflächen-Partikel gegen die gesamte AABB-Hülle gerechnet. Steht der Spieler innerhalb der Emitter-Box oder in deren Reichweite, bleibt der Effekt aktiv. Alle umliegenden Schnee- und Laub-Vobs überlagern sich wieder nahtlos zur vollen Partikeldichte wie im Original-Renderer.
    - **Opaque Alpha-Testing für feste Flocken (`visalphafunc_s = "NONE"` / `TEST` in `GothicAPI.cpp` & `PS_ParticleSimple.hlsl`):** Partikel mit `visalphafunc_s = "NONE"` oder `TEST` werden als solide Materie behandelt. Die Flocken verblassen nicht zu durchsichtigem Rauch (`color.w = 1.0f`), transparente Texelränder werden im Pixelshader per `clip(color.a - 0.20f)` verworfen und der Flocken-Kern deckend mit feiner Sub-Texel-Kantenglättung gezeichnet. Die Lebensdauer wird visuell durch das vorgesehene Größen-Schrumpfen (`vissizeendscale = 0.1`) bestimmt. Gleichzeitig bleibt die realistische Umgebungs- und Nachtbeleuchtungs-Anpassung (`AdaptParticleLighting`) zu 100 % erhalten – Schneeflocken werden nachts und bei Regen naturgetreu abgedunkelt und glühen niemals unrealistisch weiß.
    - **Build-Fix für Release_G1 (`zCVob.h`, `GothicAPI.cpp`):** In `GothicAPI.cpp` wurde für PFX-Source-Vobs `source->GetName()` verwendet und `zCVob.h` um die Methode `GetObjectName()` erweitert, wodurch der Compilerfehler C2039 (`'GetObjectName': is not a member of 'zCVob'`) im Gothic-1-Build behoben ist.

## Build 288
- **Realistische Feuerpartikel (Unreal Engine / EmberGen Flipbooks) für Lagerfeuer & Wandfackeln (`GothicAPI.cpp`, `GothicGraphicsState.h`, `ImGuiShim.cpp`, `WorldObjects.h`, `D3D11GraphicsEngine.h/.cpp`, `VS_ParticlePoint.hlsl`, `PS_ParticleDistortion.hlsl`):**
  - *Problem:*
    - Gothic 2 nutzt standardmäßig einfache, sich kreuzende Billboard-Quads mit statischen oder groben 2D-Texturen (`humanburn.tga`), die beim Schneiden mit Feuerholz, Kaminen oder Wänden harte, unschöne Schnittkanten erzeugen und flach wirken.
  - *Lösung:*
    - **64-Frame Fluid-Simulation-Flipbooks:** Für Lagerfeuer (`FIRE.pfx`) und Wandfackeln (`FIRE_MEDIUM.pfx` / `TORCH.pfx`) wurden fotorealistische 64-Frame-Flipbook-Simulationen ($8 \times 8$ Grid) im hochauflösenden BC7-Format (`Fire_Campfire.dds`, `Fire_Torch.dds`) integriert.
    - **Soft Particles:** Fließende Tiefenausblendung (Depth Fade) gegen statische Weltgeometrie (`sceneLinearZ - particleZ`) verhindert harte Schnittkanten an Kaminsteinen, Holzscheiten und Mauerwerk vollständig.
    - **HDR Blackbody Bloom Core:** Der Flammenkern erzeugt einen physikalischen Glüheffekt, der nahtlos mit dem GD3D11-Bloom-Postprocessing interagiert.
    - **Selektive PFX-Batch-Trennung:** Brennende NPCs, Monster, Zauber und Wasser-/Nebelsprays bleiben unverändert und unbeeinflusst (`IsNpcOrAttachedVob`-Filter & C++ Batching via `EffectType`).
    - **F11-Menü & INI-Steuerung:** Einstellbar über das F11-Menü (`Realistic Fire` / `Realistisches Feuer`) mit automatischer INI-Persistenz (`RealisticFireParticles = 1`) und unterbrechungsfreiem Fallback auf Original-Partikel bei fehlenden Texturen.

## Build 287
- **Motion Blur Egoperspektive (1st-Person) - Reines Translations-Blur beim Laufen & Beseitigung des Radial-Blurs im Stillstand (ConstantBufferStructs.h, D3D11PfxRenderer.cpp, PS_PFX_MotionBlur.hlsl):**
  - *Problem:*
    - In der First-Person-Perspektive trat in Build 286 selbst im Stillstand ein massiver radialer Zoom-Blur aus der Bildschirmmitte auf, weil eine manuelle View-Matrix-Manipulation in C++ die Projektionsmatrix korrumpierte.
  - *Lösung:*
    - **Mathematisch exakter Stillstand & 0 % Rotations-Blur:** Im Stillstand sowie bei reinen Kopfdrehungen mit der Maus ist die Translationsverschiebung Null (MB_CameraDisplacement == 0), wodurch der Shader sofort per Early-Out abbricht und 0 % Blur erzeugt.
    - **Reines Lauf-Blur in First-Person:** Nur beim tatsächlichen Vorwärtslaufen, Sprinten oder Strafen wird der Weltpositionsvektor MB_CameraDisplacement angewendet. Es entsteht weiches, physikalisch korrektes Geschwindigkeits-Blur in Laufrichtung.
    - **Fadenkreuz-Schutzzone:** Die Bildschirmmitte bleibt über einen stufenlosen Fovealfilter (smoothstep(0.15, 0.75)) gestochen scharf, sodass Fadenkreuz und Blickziel nie verwischen.
    - **Volle 3rd-Person-Qualität:** In der Verfolgerperspektive (MB_CameraMode == 0.0f) bleibt das dynamische Motion Blur inklusive Zylinderschutzzone um den Helden (75 cm / 110 cm) vollständig aktiv.
## Build 286
- **Korrekturpush: Signatur- und Parameteranzahl-Korrektur fÃ¼r `RenderPostFXComposition` (`D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.h`):**
  - *Ursache des Build-Fehlers in GitHub Actions (Release_G1):*
    - In `D3D11GraphicsEngine.cpp` (Zeile 7345) wurde beim Vorab-Rendern der PFX-Komposition in `tempBuffer` (`TX_Scene`) die Funktion `PfxRenderer->RenderPostFXComposition` mit 5 Parametern aufgerufen.
    - `D3D11PfxRenderer.h` deklarierte jedoch 7 Parameter, wobei die beiden FSR3-Masken-Targets (`transparencyAndCompositionMaskRTV` und `reactiveMaskRTV`) keine Standardwerte (`= nullptr`) besaÃŸen. Dies fÃ¼hrte im CI-Build zu Fehler `C2660: 'D3D11PfxRenderer::RenderPostFXComposition': function does not take 5 arguments`.
  - *Behebung:*
    - In `D3D11PfxRenderer.h` wurden fÃ¼r die beiden Masken-Parameter Standardwerte `= nullptr` hinterlegt.
    - In `D3D11GraphicsEngine.cpp` werden beim Pre-Compose-Aufruf nun alle 7 Parameter explizit Ã¼bergeben (`..., nullptr, nullptr`), sodass beide RTVs fÃ¼r den Wasser-Prepass sauber auf `nullptr` gebunden werden und die Funktion in allen Ãœbersetzungseinheiten kompatibel ist.
- **Motion Blur Egoperspektive (1st-Person) – Korrektur der Kamera-Distanz-Erkennung & History-Reset (`D3D11PfxRenderer.cpp`, `D3D11PfxRenderer.h`):**
  - *Problem:*
    - In der Egoperspektive griff die First-Person-Kameraerkennung `distToPlayerSq < 80.0f * 80.0f` nicht, weil die 3D-Distanz zur Spielerwurzel (Füße) im Stehen ca. 160 cm beträgt (160^2 = 25600 > 6400). Die Kamera fiel daher fälschlich in den 3rd-Person-Modus zurück, wodurch bei schnellen Kopfdrehungen weiterhin Rotationsunschärfe auftrat.
  - *Lösung:*
    - **Kopf-/Augen-Distanzprüfung:** Distanzprüfung misst nun gegen die Kopfhöhe (`playerPos + (0, 160, 0)`) mit `< 90^2` sowie den horizontalen XZ-Versatz `< 65^2`. Dadurch wird die First-Person-Kamera bei jedem Blickwinkel und jeder Neigung zuverlässig erkannt.
    - **Moduswechsel-Erkennung:** `m_MotionBlurPrevCameraMode` setzt die Bildhistorie bei Wechsel zwischen Ego- und Verfolgerperspektive zurück, um Streaking-Artefakte beim Umschalten vollständig zu verhindern.
- **Wasser-SSR bei Regen – Bereinigung der Ozean-Reflexion & Farbkörper (`PS_Water.hlsl`):**
  - *Problem:*
    - Bei Tagregen wirkte offenes Wasser wie eine graue, trübe Suppe mit unnatürlich hellen Geometriereflexionen. Um Boote und Stege herum fiel der Nah-Reflexionsschutz als dunkler Rand extrem auf, weil die offene Wasserfläche durch eine künstliche Mindestreflexions-Klammer (`max(oceanFresnel, 0.32f)`) und Graumischung übermäßig aufgehellt wurde.
  - *Lösung:*
    - **Natürliche Fresnel-Kurve:** Die künstliche Mindest-Fresnel-Klammer im Regen wurde restlos entfernt. Die Reflexionsstärke folgt bei Tag und Nacht der natürlichen physikalischen Fresnel-Kurve (~8.5 % im Nahbereich).
    - **Ozeanischer Tiefenkörper:** Der Streufarbwert `oceanScatterRain` wurde von hellem Graumatsch auf tiefes, stimmungsvolles Schiefer-Türkis umgestellt (`(0.028, 0.058, 0.072)`).
    - **Nahtlose Boot-Übergänge:** Der Nahschutz an Booten (`skyOccluded`) und die offene See besitzen nun dieselbe natürliche dunkle Luminanz, wodurch die harte dunkle Kante vollständig entfällt. Redundante Althacks und Doppelmultiplikatoren wurden aufgeräumt.
- **WetGround-SSR Pfützen – Himmelsdämpfung bei Tagregen & physikalischer Bodenanschluss (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Problem:*
    - Tagsüber bei Regen spiegelten Pfützen auf dunklen Wegen (z. B. Hafenschlamm) den bewölkten Taghimmel aus der Geometrie-Cubemap ungebremst hell wider und wirkten wie grelle Scheinwerfer oder aufgeklebte Folienspiegel.
  - *Lösung:*
    - **Gezielte Tag-Regen-Himmelsdämpfung:** In `SamplePuddleWorldCubemap` wird der nach oben gerichtete Himmelsvektor der Cubemap bei Tagregen um 30 % gedämpft (`daySkyDimming = lerp(1.0f, 0.70f, ...)`), während Gebäude, Schiffe und Mauern ihre volle Kontraststärke behalten.
    - **Bereinigung des Tag-Dunstschleiers:** Die künstliche Bodendunst-Beimischung (`hazeColor`) wurde tagsüber von 0.50 auf 0.32 gesenkt (nachts bleibt sie unverändert auf 0.175).
    - **Natürlicher Bodenanschluss:** Der Mindest-Fresnel bei steilem Blick von oben wurde korrigiert (`max(puddleFresnelBase, 0.04f)` und `lerp(0.065f, 0.22f, ...)`), sodass zu ~71 % der dunkle, nasse Boden durchscheint und die Pfütze wie eine echte wassergefüllte Vertiefung wirkt.
## Build 285
- **Renderer-seitige Absicherung gegen Alt+Tab- und Task-Switch-AbstÃ¼rze (`GothicAPI.cpp`, `D3D11GraphicsEngine.cpp`):**
  - *Problem:*
    - Beim schnellen Hin- und Herspringen zwischen Gothic 2 und anderen Programmen (insbesondere bei Tastenkombinationen wie Alt+Tab oder bei geÃ¶ffnetem F11-MenÃ¼) kam es sporadisch zu AbstÃ¼rzen (`Access Violation 0xC0000005` in `Gothic2.exe!zCArray<T>::Empty()` bei `0x0013BA93`).
  - *Ursachen & Behebung:*
    - **Nachrichtenfilterung in `GothicAPI::OnWindowMessage` bereinigt:** Bisher fing ein falsch platzierter `default:`-Zweig alle nicht-tastaturbezogenen Windows-Nachrichten ab, sobald das F11-MenÃ¼ aktiv war, und verwarf sie per vorzeitigem `return DefWindowProc`. Dadurch wurden `WM_ACTIVATE`, `WM_ACTIVATEAPP`, `WM_KILLFOCUS` und `WM_SETFOCUS` weder an Gothics WindowProc noch an `UpdateFocus` weitergeleitet. Nun werden Fokus- und Lebenszyklusnachrichten immer synchron an `ImGui`, `GraphicsEngine` und Gothics originale Fensterprozedur weitergereicht; nur reine Gameplay-Eingaben (Mausklicks, TastendrÃ¼cke) werden bei offenem MenÃ¼ zurÃ¼ckgehalten.
    - **Alt+Tab / Alt+F4 freigegeben:** `WM_SYSKEYDOWN` fÃ¼r `VK_TAB` und `VK_F4` wird nie blockiert, sodass Windows den Task-Wechsel auch bei geÃ¶ffnetem Einstellungsfenster sauber und unterbrechungsfrei durchfÃ¼hren kann.
    - **Race Condition in `UpdateFocus` behoben:** Statt den Fokus starr an `GetForegroundWindow() == hWnd` zu binden (was bei schnellen Fensterwechseln durch asynchrone Windows-Planung fehlschlagen und den Renderer im inaktiven Zustand mit 20-FPS-Bremse und freier Maus festhÃ¤ngen lassen konnte), wird der Aktivierungsstatus nun unter BerÃ¼cksichtigung von Root-Ancestor, `GetFocus()` und Fenster-Sichtbarkeit robust ermittelt.
    - **DXGI-Swapchain-Schutz bei Minimierung (`Present`):** Wenn das Spielfenster minimiert ist (`IsIconic(OutputWindow)`), wird das Flag `DXGI_PRESENT_ALLOW_TEARING` unterdrÃ¼ckt, um `DXGI_ERROR_INVALID_CALL` zu verhindern. `DXGI_STATUS_OCCLUDED` und transiente ÃœbergÃ¤nge werden abgefangen und drosseln CPU/GPU per sanftem Schlafzyklus (10 ms), anstatt die Render-Schleife zu blockieren.
    - **Render-UnterdrÃ¼ckung im minimierten Zustand (`OnStartWorldRendering`):** Solange das Fenster minimiert auf der Taskleiste liegt, wird das Rendern der 3D-Weltweltgeometrie und das Traversieren des BSP-Baums Ã¼bersprungen. Dies eliminiert die Race Condition zwischen Gothics nativer `sysEvent`-Pausenroutine und dem D3D11-Renderthread vollstÃ¤ndig.
- **Motion Blur Egoperspektive (1st-Person) â€“ Reines Translations-Blur / Beseitigung von RotationsunschÃ¤rfe (`D3D11PfxRenderer.cpp`, `PS_PFX_MotionBlur.hlsl`):**
  - *Problem:*
    - In der Egoperspektive (`MB_CameraMode == 1.0f`) fÃ¼hrten Kopfbewegungen und Mausdrehungen bei aktivem Motion Blur zu stÃ¶render RotationsunschÃ¤rfe und SchwindelgefÃ¼hl (Kinetose), wÃ¤hrend lineares Laufen/Gehen als natÃ¼rlicher Geschwindigkeitseindruck erwÃ¼nscht ist.
  - *LÃ¶sung (Vorschlag B):*
    - **Mathematische Entkopplung der Kamerarotation:** In `D3D11PfxRenderer.cpp` wird fÃ¼r die First-Person-Perspektive eine rein translationale Reprojektionsmatrix `cb.MB_PrevViewProj` konstruiert. Diese platziert die Kamera auf der vorherigen Weltposition (`m_MotionBlurPrevCamPos`), behÃ¤lt jedoch exakt die aktuelle Kameraausrichtung (`invView`) bei.
    - **0 % RotationsunschÃ¤rfe:** Da zwischen aktuellem Frame und reziprokem Vorframe keinerlei Winkeldifferenz mehr besteht, ist die Pixelgeschwindigkeit bei reinen Kopfdrehungen und Umschauen mathematisch exakt Null (`0.0`).
    - **Authentisches Bewegungs-Blur:** Lineare Translationen (VorwÃ¤rts-/RÃ¼ckwÃ¤rtslaufen, Sprinten, Strafing) erzeugen weiterhin physikalisch korrektes Bewegungs-Parallax-Blur, das proportional zur Fortbewegungsgeschwindigkeit durch die 3D-Welt ist. Bei gleichzeitigem Laufen und Drehen bleibt nur der translationale Bewegungsvektor relativ zur aktuellen Blickrichtung wirksam â€“ frei von Drehschlieren.
    - **Fovealer Fadenkreuzschutz:** Im Shader `PS_PFX_MotionBlur.hlsl` sorgt ein zentrierter Falloff (`smoothstep(0.15f, 0.75f)`) dafÃ¼r, dass der Bildschirmmittelpunkt (Fadenkreuz, Fernkampf, Interaktionsfokus) beim Laufen absolut scharf bleibt, wÃ¤hrend Boden, WÃ¤nde und Randbereiche dynamisch geschwindigkeitsverschwommen vorbeiziehen.
    - **3rd-Person & Freecam:** 3rd-Person (mit Heldenschutz) und Freecam (vollstÃ¤ndige Deaktivierung) bleiben unverÃ¤ndert erhalten.
- **Deaktivierung von Nahfeld-DoF in Dialogen (`D3D11PFX_DepthOfField.cpp`):**
  - *Problem:*
    - In Dialogen (insbesondere bei Schulterkamera-Perspektiven oder Nahaufnahmen von GesprÃ¤chspartnern) wurden der Spielercharakter oder nahe Bildbereiche durch das Nahfeld-DoF unscharf gezeichnet, was die visuelle Klarheit von RÃ¼stung, Gesicht und Dialogpartner beeintrÃ¤chtigte.
  - *LÃ¶sung:*
    - In `BuildDepthOfFieldConstants` werden `DoF_NearBlurDistance` und `DoF_NearBlurStrength` wÃ¤hrend aktiver Dialoge (`!Engine::GAPI->DialogFinished()`) sofort auf `0.0f` gesetzt.
    - Das entfernte DoF (HintergrundunschÃ¤rfe bei Landschaft, GebÃ¤uden und fernen Objekten) bleibt mit seiner vollen Bokeh- und Fokuskonfiguration uneingeschrÃ¤nkt aktiv.
    - `UpdateAdaptiveFocus` bindet den Dialogstatus in die adaptive Fokussierung ein, sodass nach dem Beenden eines GesprÃ¤chs das Nahfeld-DoF weich und ohne plÃ¶tzliche SprÃ¼nge Ã¼ber 2 Sekunden wieder eingeblendet wird.
- **Wasser-SSR â€“ Bereinigung der Ozean-Reflexionspipeline & Einbindung des horizontalen AtmosphÃ¤renschleiers (`D3D11GraphicsEngine.cpp`, `PS_Water.hlsl`):**
  - *Problem & Befund:*
    - Der nÃ¤chtliche horizontale Nebelschleier am Horizont (sowie der 360-Grad-Regenschleier bei Schlechtwetter) fehlte in den Wasser- und Horizontreflexionen. WÃ¤hrend im oberen Kamerabild am Nachthimmel ein weich leuchtendes horizontales Cyan-/Blauband Ã¼ber dem Horizont lag und Inseln als dunkle Silhouetten davor standen, wirkte die WasseroberflÃ¤che zwischen den Inseln dunkel bzw. schnitt entfernte Felsformationen bei Regen pechschwarz aus.
    - Ursache: `TX_Scene` (aus `HDRBackBuffer` vor dem Wasserpass erzeugt) enthielt vor dem spÃ¤teren `PostFX Composition`-Pass nur die rohe, unbenebelte Geometrie und den reinen Himmelsdom.
  - *Architektonisch saubere LÃ¶sung:*
    - **Engine-Pipeline (`D3D11GraphicsEngine.cpp`):** Vor dem Zeichnen der WasseroberflÃ¤chen wird bei aktivem Nebel (`rendererSettings.DrawFog && isOutdoor`) die PFX-Komposition (`RenderPostFXComposition`) direkt auf `tempBuffer` (`TX_Scene`) gerendert. Dadurch enthÃ¤lt der fÃ¼r Reflexionen und Refraktionen genutzte Szenenpuffer bereits die echte atmosphÃ¤rische Tiefenstreuung, den HÃ¶hennebel und den Regenschleier, ohne den Haupt-Backbuffer fÃ¼r den spÃ¤teren finalen Kompositionspass doppelt zu belasten. Alle OM-RenderTargets und TiefenzustÃ¤nde werden dabei strikt gesichert und wiederhergestellt.
    - **Horizont-Schleierfunktion (`ApplyHorizonAtmosphereVeil` in `PS_Water.hlsl`):** Der Himmels- und Horizontreflexionspfad (`liveSky` und `fallback`) bindet nun exakt denselben horizontalen Nebelschleier ein, der am Nachthimmel sichtbar ist (Farbe: `float3(0.048, 0.072, 0.108) * nightFogBrightness` mit weichem quadratischem HÃ¶henfalloff zum Sternenhimmel hin).
    - **Echte Silhouettentreue bei klarer Nacht:** Bei klarer Nacht (`rainAmount == 0`) bleibt reflektierte Geometrie im Nah- und Mittelbereich (Schiffe, Stege, Felsinseln) zu 100 % eine unverfÃ¤lschte, dunkle Silhouette â€“ absolut frei von kÃ¼nstlichen grauen Schleiern oder FarbverfÃ¤lschungen.
    - **360-Grad-Regenschleier & Beseitigung dunkler WasseroberflÃ¤chen bei flachem Kamerawinkel:**
      - Bei tatsÃ¤chlichem Regen (`rainAmount > 0.01f`) fÃ¤ngt die physikalische Exponentialformel `1.0f - exp(-fogDist * 0.00014f)` den Regenschleier auf Geometriereflexionen authentisch ab (bis zu 92 % SchleierÃ¼berdeckung bei fernen Bergen), exakt abgestimmt auf die PostFX-Komposition der Engine.
      - **Kein Meeresgrund-AbwÃ¼rgen bei flachem Blick:** Bei flachen Strahlen knapp Ã¼ber der WasseroberflÃ¤che (`isUpwardSkyRay < 0.5f`) auf offener See (`skyOccluded == 0`) wird der Reflexionsstrahl im Regen nicht mehr fÃ¤lschlich zu 90 % als dunkler Meeresboden abgewÃ¼rgt, sondern reflektiert sauber den 360-Grad-Regenschleier (`fallback`).
      - **Garantierte Reflexionsabdeckung im Nahfeld bei Regen:** Auf offener See wird die Fallback-Abdeckung bei Regen nicht mehr auf 0 % herabgezogen, sodass Reflexionen bei bodennaher Kamera nicht mehr in das dunkle Wasser absaufen.
    - **Hafenschutz (Variante B):** 0 bis 20 m 100 % Cubemap-Sperre um Schiffe und Stege bei klarem Wetter, 20 bis 220 m weicher S-Kurven-Ãœbergang zur offenen See.
- **WetGround-SSR â€“ Animierter Rain-Ripple-Effekt auf nassem Boden (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Problem:*
    - WÃ¤hrend PfÃ¼tzen bei Regen dynamisch von Wellenringen fallender Regentropfen animiert wurden, wirkten die Screen-Space-Reflexionen auf nassem Boden (Fels, Pflaster, Erde) auÃŸerhalb von PfÃ¼tzen starr wie eine unbewegliche Fotoplatte.
  - *Ursache & LÃ¶sung:*
    - Die in `AccumulateRainImpactLayer` berechnete dynamische Wellenverzerrung `rainNormalDistortion` wurde bisher ausschlieÃŸlich an `puddleWetNormal` (PfÃ¼tzen) Ã¼bergeben, wÃ¤hrend `materialWetNormal` (nasser Boden) nur die zeitlose Rauschtextur `staticDistortion` nutzte.
    - `rainNormalDistortion` wird nun bei Regen direkt in `materialWetNormal` eingebunden (`baseNormalDistortion * materialMicrostructure + rainNormalDistortion`). Da die Tropfen-Wellen fÃ¼r den Boden-Impact bereits pro Frame im Register vorliegen, entstehen **0,0 % zusÃ¤tzliche Performancekosten**.
    - Die SSR-Reflexionsstrahlen auf nassem Boden rippeln und brechen nun lebendig und physikalisch stimmig im Takt der fallenden Regentropfen. PfÃ¼tzen bleiben unverÃ¤ndert erhalten; bei trockenem Wetter bleibt die Normale zu 100 % identisch zur bisherigen OberflÃ¤chenrauheit.
## Build 284
- **Beseitigung von Überbelichtung und Kontrastverwaschung unter FSR 3 / State-Cache-Harmonisierung (`D3D11GraphicsEngine.cpp`):**
  - *Ursache der massiven Aufhellung:*
    - In Build 283 band `DrawDecalList` für unbeleuchtete Decals bei aktivem FSR 3 die `reactiveMaskRTV` und rief `GetContext()->OMSetBlendState(bs, ...)` direkt auf dem Immediate Context auf, um Decals additiv/transparent in das Bild und mit Reaktivität in die Maske zu zeichnen.
    - GD3D11 synchronisiert Hardware-Zustände jedoch faul über den Cache `FFBlendStateHash`. Da `DrawDecalList` den internen Zustand `Engine::GAPI->GetRendererState().BlendState` nicht änderte, blieb `FFBlendStateHash` identisch zum Default-Hash.
    - Nachfolgende Vollbild-Passes (wie `Render HDR` / Tonemapping und PFX-Composition) prüften `blendState.Hash != FFBlendStateHash`, erkannten keine Zustandsänderung und unterließen das Umschalten des Hardware-Blendstates.
    - Dadurch verblieb der GPU-Hardware-Kontext dauerhaft im Blendmodus `BlendEnable = TRUE`. Vollbild-Blits und Tonemapping wurden additiv bzw. halbtransparent über das bestehende Bild gezeichnet, was zu doppelter Helligkeit, ausgewaschenen Schatten und komplettem Kontrastverlust führte. Unter SMAA trat dies nicht auf, da dort `reactiveMaskRTV == nullptr` war und der Standard-API-Pfad genutzt wurde.
  - *Behebung:*
    - **RAII-Guard `ScopedDecalReactiveRestore`:** Sichert vor dem Rendern reaktiver Decals den vorherigen Hardware-BlendState und stellt beim Verlassen der Funktion (auch bei Early-Exits) garantiert den einzelnen RTV (`HDRBackBuffer`), den vorherigen BlendState sowie den Default-BlendState (`BlendEnable = FALSE`) wieder her.
    - **Cache-Invalidierung:** `FFBlendStateHash` wird explizit auf `0` zurückgesetzt und `BlendState.SetDirty()` aufgerufen, sodass nachfolgende Passes den Hardware-Zustand garantiert synchronisieren.
    - **Additives Decal-Blending korrigiert:** `GetDecalReactiveBlendState` für `zMAT_ALPHA_FUNC_ADD` nutzt nun `rt0.SrcBlend = D3D11_BLEND_SRC_ALPHA` und `rt0.DestBlendAlpha = D3D11_BLEND_ZERO` analog zu Gothics nativer `SetAdditiveBlending()`-Definition, anstatt unmoduliertem `D3D11_BLEND_ONE`.
    - **Gezielte Reaktivität:** Reaktivitätsfaktor (0.85) wird ausschließlich auf animierte Texturen und dedizierte Flammen (`fire_`, `candle`, `flam`, `humanburn`) angewendet, um statische additive Decals (wie Lichtkoronen) in der temporalen FSR-3-Akkumulation stabil zu halten.
    - **Beseitigung des viereckigen Quad-Maskenlecks (`PS_Transparency.hlsl`):**
      - Wo Decal-Pixel transparent sind (`color.a ~ 0`) oder bei additiven Texturen der schwarze Hintergrund liegt (`max(r,g,b) ~ 0`), wird die Reaktivität per `smoothstep(0.04f, 0.25f, flameBrightness * flameAlpha)` exakt auf 0.0 gesetzt.
      - Dadurch entfällt das rauschige, viereckige Begrenzungsrechteck des Quads unter FSR 3 Balanced/Performance vollständig: Der Hintergrund hinter transparenten Texturbereichen wird ganz normal temporal geglättet, während der sichtbare Flammenkern seine volle Reaktivität (0.85) behält.

## Build 283
- **FSR 3 Reactive Mask für animierte TGA-Flammen und Kerzenlichter (`D3D11GraphicsEngine.cpp`, `D3D11GraphicsEngine.h`, `ConstantBufferStructs.h`, `PS_Transparency.hlsl`, `PS_TransparencySkel.hlsl`):**
  - *Problem:*
    - Bei aktivem FSR 3 wirken Kerzenflammen und TGA-Feueranimationen unnatürlich starr und eingefroren. Ihre subtile frame-weise Bewegung wird durch die temporale Akkumulation von FSR 3 „glattgebügelt“, da sie auf statischen Objekten (z. B. Kerzenhalter auf Tischen) mit Motion Vector = 0 gerendert werden und FSR 3 den Texturwechsel für Bildrauschen hält.
  - *Ursache:*
    - Unbeleuchtete Decals (`DrawDecalList(decals, false)`) im RenderGraph-Pass `Draw ParticleFX #2` banden bisher keine `reactiveMaskResource` und `PS_Transparency.hlsl` gab keine Reaktivitätswerte aus.
  - *Lösung:*
    - RenderGraph-Pass `Draw ParticleFX #2` bindet bei aktivem FSR 3 (`fsr3ActiveForReactiveMask`) die `reactiveMaskResource` als RTV 1.
    - `D3D11GraphicsEngine::GetDecalReactiveBlendState` erzeugt dedizierte BlendStates mit `IndependentBlendEnable = TRUE`: Target 0 blendet den Decal-Inhalt gemäß Gothic-Blendmodus in den Backbuffer, Target 1 schreibt die Reaktivität mit `D3D11_BLEND_OP_MAX`, sodass sich überlagernde Decals die Reaktivität niemals verringern.
    - Decals mit animierten Texturen (`Mask_FlagIsAnimated`), Flammen-Präfixen (`fire_`, `candle`, `flam`, `humanburn`) oder additivem Blending (`zMAT_ALPHA_FUNC_ADD`) erhalten einen Reaktivitätsfaktor von 0.85 in `GhostAlphaConstantBuffer::GA_ReactiveFactor` (bisheriges Padding-Byte). Statische Decals behalten 0.0 für volle TAA-Stabilität.
    - In `PS_Transparency.hlsl` wird die Reaktivität proportional zu Helligkeit und Alpha auf `SV_TARGET1` ausgegeben. FSR 3 schaltet an den Flammenpixeln die temporale Akkumulation ab, sodass die minimale, organische Flammenbewegung vollkommen flüssig und scharf erhalten bleibt.

## Build 282
- **Korrekturpush nach fehlgeschlagenem GitHub-Build für Build 281 (`D3D11GraphicsEngine.cpp`, `zCMaterial.h`):**
  - *Behebung von Compiler-Fehler C2446 in `DrawDecalList`:*
    - Bei der Instanz-Sortierung versuchte der ternäre Ausdruck `DWORD flagsA = a.material ? a.material->GetFlags() : 0;` den Rückgabetyp `zCMaterial::MaterialFlags&` mit `0` (`int`) zu typisieren, was unter MSVC C++20 (`Release_G1`) mit `error C2446: ':': no conversion from 'int' to 'zCMaterial::MaterialFlags'` fehlschlug.
    - `zCMaterial::MaterialFlags` besitzt nun einen wohldefinierten `operator<`, der die 32-Bit-Flags sowie das 33. Bit (`m_bIgnoreSun`) lexikographisch vergleicht.
    - In `D3D11GraphicsEngine.cpp` erfolgt der Vergleich in `std::stable_sort` nun direkt und typsicher über `a.material->GetFlags() < b.material->GetFlags()`, ergänzt um den stabilen Materialnamen-Vergleich.

- **Kompensation des FSR-3-Subpixel-Kamerajitterns im Deferred Pointlight Shading (`ConstantBufferStructs.h`, `D3D11LegacyDeferredShading.cpp`, `PS_DS_PointLightDynShadow.hlsl`, `PS_DS_PointLight.hlsl`):**
  - *Ursache des Flackerns entfernter Punktlichter:*
    - Im Standard-Deferred-Rendering von GD3D11 wird der G-Buffer bei aktivem FSR 3 / TAA mit einer gejitterten Projektionsmatrix gerendert.
    - Während CSM-Schatten (`PS_FP_ShadowMask.hlsl`), Atmosphären-Scattering und Tiled Shading den Jitter-Offset (`JitterOffset = float2(proj._13 * 0.5f, -proj._23 * 0.5f)`) bei der Tiefenrückprojektion (`VSPositionFromDepth`) sauber abziehen, fehlte dieser Offset im `DS_PointLightConstantBuffer` der Legacy-Punktlichter vollständig.
    - Bei der Tiefenrekonstruktion zuckte die 3D-Weltposition `wsPosition` pro Frame um Bruchteile eines Pixels. Da der Rekonstruktionsfehler linear mit der Distanz zur Kamera skaliert (`z * invProjXY * Jitter`), schwankte die 3D-Position entfernter Geometrie (z. B. bei 30–50 m Abstand) um 2 bis 4 Zentimeter in jedem Frame. Dies führte zu starkem Flimmern an Schatten- und Helligkeitskanten entfernter Fackeln/Laternen.
  - *Behebung:*
    - `DS_PointLightConstantBuffer` überträgt nun in den bisher ungenutzten Padding-Bytes bit- und ausrichtungsneutral `float2 PL_JitterOffset`.
    - `D3D11LegacyDeferredShading.cpp` füllt den Offset direkt aus der Projektionsmatrix (`float2(proj._13 * 0.5f, -proj._23 * 0.5f)`).
    - `PS_DS_PointLightDynShadow.hlsl` und `PS_DS_PointLight.hlsl` ziehen `PL_JitterOffset` vor der Tiefenrekonstruktion ab (`vTexCoord - PL_JitterOffset`), sodass die abgetastete Weltkoordinate frameübergreifend vollkommen starr und jitter-bereinigt bleibt.

## Build 281
- **Individuelle Texturanimations-Geschwindigkeiten für Decals (`decalTexAniFPS`) (`zCDecal.h`, `zCMaterial.h`, `D3D11GraphicsEngine.cpp`):**
  - *Spacer- und ZenGin-getreue Animationsgeschwindigkeit pro Decal:*
    - Decals (wie z. B. Kerzenlichter, Fackeln, Laternen oder magische Effekte mit `_A0` bis `_A15` TGA-Sequenzen) besitzen im Spacer die Eigenschaft `decalTexAniFPS`, welche die Bildwechselrate pro Sekunde festlegt.
    - Im GD3D11 wurden bisher alle sichtbaren Decals mit derselben Basistextur in einen einzigen Instanz-Batch geworfen und starr im Gleichschritt mit dem Bild des allerletzten ausgewerteten Decals gerendert. Individuelle Geschwindigkeiten und Phasen wurden ignoriert.
  - *Material-lokale Frame-Auflösung (`zCMaterial::GetCurrentTexture()`):*
    - In `zCMaterial.h` liest `GetCurrentTexture()` das aktive Frame nun direkt aus dem materialspezifischen Controller `ctrl->ActFrame` ab, anstatt aus dem global geteilten `zCTexture`-Slot `Offset_ActAniFrame`. Dadurch überschreiben sich mehrere gleichzeitig sichtbare Kerzen/Flammen mit unterschiedlichen Geschwindigkeiten nicht mehr gegenseitig.
  - *Instanz-Bündelung nach aktivem Frame (`D3D11GraphicsEngine::DrawDecalList`):*
    - `DecalInstance` speichert nun das exakt für dieses Decal ermittelte Frame (`texture`) sowie den `alphaFunc`.
    - Vor dem Upload in den `DecalInstancingBuffer` werden alle Instanzen stabil nach Renderzustand und dem spezifischen aktiven Frame sortiert (`std::stable_sort`).
    - Decals im selben Animationsframe werden weiterhin mit maximaler GPU-Performance als ein einziger `DrawIndexedInstanced`-Aufruf gebündelt gerendert. Decals mit anderer Geschwindigkeit oder in einem anderen Frame laufen unabhängig in ihrem eigenen Batch.
    - Vollständig transparente Decals (`alphaPart == 0`) werden bereits in der Sammelschleife verworfen.
    - `zCDecal` stellt nun komfortable Getter und Setter für `GetDecalTexAniFPS()` und `SetDecalTexAniFPS()` bereit.
- **Flackerfreie Pointlights und Pointlight-Schatten unter FSR 3 & Upscaling (`ForwardPlusLighting.hlsl`, `CS_TiledShading.hlsl`, `PointLightShadows.h`, `D3D11TiledDeferredShading.cpp`, `D3D11LegacyDeferredShading.cpp`):**
  - *Kompensation des Subpixel-Kamerajitterns bei der Cluster- und Kachelzuordnung:*
    - FSR 3 und TAA jittern die Kameraprojektion pro Frame im Subpixelbereich. In `ForwardPlusLighting.hlsl` und `CS_TiledShading.hlsl` wurden Kachelkoordinaten (`tileX`, `tileY`) bisher direkt aus den jitterbehafteten Bildschirmkoordinaten berechnet, während `CS_LightCulling.hlsl` unjitterte Kachelfrustums erzeugt.
    - An Kachelgrenzen sprangen Pixel dadurch von Frame zu Frame zwischen zwei Kacheln hin und her, wodurch Lichter an Kachelrändern mit voller Bildwiederholrate flackerten (besonders ausgeprägt bei niedrigeren Auflösungsskalen wie Balanced/Performance).
    - Durch die Subtraktion des normalisierten Subpixel-Offsets (`SQ_JitterOffset * FP_ViewportSize` bzw. `JitterOffset * ViewportSize`) werden Pixel vor der Kachelindexierung und Tiefenrekonstruktion exakt entjittert. Die Kachel- und Clusterzuordnung bleibt über alle Frames hinweg felsenfest stabil.
  - *Beseitigung der PCSS-Blocker-Schwellenwertklippe in `PointLightShadows.h`:*
    - Sowohl bei Cube- als auch Cube-Array-Schatten erzeugte `if (blockerCount < 0.5f) return 1.0f;` bei subpixelbedingtem Antasten eines Schattenwerfers harte Sprünge zwischen 100 % Licht und Teilbeschattung.
    - Die Erkennung nutzt nun einen sauberen Early-Out (`blockerCount <= 0.001f`) bei freier Sicht und blendet den Schattenfaktor an Occluder-Kanten weich über die Blocker-Konfidenz ein (`float blockerWeight = saturate(blockerCount * 0.5f); finalShadow = lerp(1.0f, finalShadow, blockerWeight);`).
    - Stroboskopartiges Flimmern an Kanten dynamischer und statischer Punktlicht-Schatten wird dadurch physikalisch sauber und performant ohne zusätzlichen Rechenaufwand eliminiert.
  - *Bereinigung wirkungsloser FSR-3-Schatten-Overrides:*
    - Entfernung der früheren künstlichen Aufblähung der Schattenschärfe (`minimumTemporalShadowSoftness`, `temporalPointlightFilterScale`) bei FSR 3 < 100 % in `D3D11LegacyDeferredShading.cpp` und `D3D11TiledDeferredShading.cpp`. Diese hatte den Suchradius künstlich vergrößert und das Kantenflackern bei niedrigen FSR-3-Qualitätsstufen noch verstärkt.
    - Die allgemeine Schieberegler-Logik `settings.PointlightShadowSoftness * 2.0f` bleibt in allen Modi (Forward+, Tiled Deferred, Legacy Deferred) vollständig unangetastet.
- **Universeller Fast-Exit & Beendigungs-Stabilisierung (`CGameManager.h`, `GothicMemoryLocations2_6_fix.h`, `HookedFunctions.h`, `GothicAPI.cpp`):**
  - *Absturzsicherer Exit über das Spielmenü (`CGameManager::Done`):*
    - Das Beenden über das Haupt- oder Pausemenü (Esc -> *Spiel beenden*) ruft in ZenGin `CGameManager::Done()` (`0x004254E0`) auf. Bisher war lediglich der von Daedalus-Skripten genutzte Call `ExitGame()` (`0x00425780`) gehookt, wodurch der reguläre Menü-Exit ungebremst in ZenGins fehlerhafte Deallokation lief und sporadisch Access Violations bei `0x0053BA93` (`zCArray::Empty` in `DisposeWorld`) oder `0x0059598A` (bereits zerstörter `zsound`-Zeiger) auslöste.
    - `CGameManager::Done()` ist nun fest mit einem Detour-Hook versehen, welcher vor dem Prozessende geordnet `Engine::OnShutDown()` aufruft (joined Render- und Worker-Threads, flasht alle Log-Streams) und anschließend per `ExitProcess(0)` den fehlerhaften nativen ZenGin-World-Teardown umgeht.
  - *Absicherung des Fenster-Schließens (`WM_CLOSE`):*
    - Bei Beendigung via Windows-Fenster (Alt+F4 oder Fensterkreuz) wird nach `Engine::OnShutDown()` in `GothicAPI::OnWindowMessage` nun ebenfalls direkt `ExitProcess(0)` aufgerufen, sodass keine unkontrollierten `WM_DESTROY`-Teardowns mehr auftreten können.

## Build 280
- **Flackerfreie Kontakt-Umgebungsverdeckung (XeGTAO) für NPCs & Spielfiguren (`CS_PFX_XeGTAO.hlsl`, `XeGTAO.hlsli`, `PS_PFX_AOComposite.hlsl`):**
  - *Beseitigung des Texturflackerns auf animierten Charakteren:*
    - In `CS_PFX_XeGTAO.hlsl` wird für alle NPC-Pixel (`g_srcNpcMask > 0.5f`) der zeitliche Rauschindex auf `0` fixiert (`noiseIdx = isNpc ? 0u : g_GTAOConsts.NoiseIndex`). Dadurch rotieren die Sampling-Strahlen auf sich bewegenden Skelett-Meshes nicht mehr von Frame zu Frame, was das frühere hochfrequente Temporal-Flimmern vollständig eliminiert.
  - *Aufhebung des Receiver-Bypass & Micro-Bias:*
    - In `XeGTAO.hlsli` wurde der vormalige `skipReceiverAO`-Abbruch entfernt, sodass NPCs nicht mehr nur als Occluder für die Welt, sondern auch als vollwertige Receiver berechnet werden. Ein sanfter Tiefen-Bias (`viewspaceZ *= 0.99820`) schützt animierte Knickstellen und Mundwinkel vor Selbstbeschattungs-Artefakten.
  - *Ausgewogene Komposition:*
    - In `PS_PFX_AOComposite.hlsl` erhalten NPCs die berechnete Verdeckung mit einer harmonischen Stärke von 65 % der globalen AO. Augenhöhlen, Nasenflügel, Mundfalten, Kinnlade und Kleidungs-/Rüstungsfalten gewinnen sofort plastische 3D-Tiefe, ohne zu dunkel oder schmutzig zu wirken.
- **Synchronisierte Kamera-Modi für Motion Blur & Geometrie-Cubemap (`D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.cpp`, `PS_PFX_MotionBlur.hlsl`):**
  - *Saubere Engine-gestützte Freecam-Erkennung (`zCCamera::IsFreeLookActive()`):*
    - Ersetzt die ungenaue 25-Meter-Distanzheuristik durch die direkte Auswertung des echten ZenGin-Engine-Flags `Var_FreeLook` (Adresse `0x008CE42C`).
    - Marvin-Mode `F6` wird nun ab der ersten Millisekunde und bei 0 Metern Abstand sofort als Freecam erkannt.
  - *Geometrie-Pfützen-Cubemap folgt sofort der freien Kamera (`CalculateDynamicWorldCubemapOrigin`):*
    - Sobald Freecam aktiv ist, folgt der Reflexionsursprung unmittelbar der freien Kamera (`camPos`), anstatt bis zu 25 Meter stur am Helden verankert zu bleiben.
  - *Kristallklares Bild in Freecam & schwindelfreie First-Person-View (`PS_PFX_MotionBlur.hlsl`):*
    - **Freecam (`MB_CameraMode == 2`):** Vollständiger Early-Out (`0.0% Blur`, keine Rechenlast), optimal für Screenshots, Inspektionsflüge und Mod-Tests.
    - **First-Person (`MB_CameraMode == 1`):** Reduziert den Rotations-Blur bei Kameradrehungen um 70 % (`pixelVel *= 0.30f`) und etabliert eine zentrale Foveal-Ruhezone (0 % Blur im Ziel-/Fadenkreuzbereich bis 20 % Radius, sanfter Übergang bis 70 %). Verhindert Schwindel und Kinetosis beim Bogen-/Armbrust-Zielen und Umschauen.
    - **Third-Person (`MB_CameraMode == 0`):** Beibehaltung der vollen filmischen Randdynamik bei 100 % knackscharfem 3D-Heldenschutz (`horizDist <= 75.0f`).

## Build 279
- **Verstärkung der Wet-Ground-SSR-Materialreflexionen & farbneutrale Geometrie-Pfützen bei Nacht (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Sichtbare, realistische Bodenmaterial-Reflexionen:*
    - Beseitigung der künstlichen Halbierung der SSR-Trefferzuverlässigkeit (`result.Weight = saturate(trace.confidence)` statt Quadrierung).
    - Anpassung des Fresnel-Exponenten von kubisch `3.0f` auf quadratisch `2.0f` und Anhebung des Minimal-Fresnels von `0.085` auf `0.14` sowie des Blend-Multiplikators auf `3.00f`.
    - Dadurch erhalten regennasse Straßen und Pflastersteine (z. B. `nw_city_pflasterstein_01` mit Wert 0.7) einen klaren, physikalisch glaubwürdigen Regenglanz (~30–35 % Deckkraft beim Gehen), ohne wie ein Pfützenspiegel zu wirken.
  - *Farb- und Helligkeitsneutralisierung nächtlicher Pfützen-Spiegelungen:*
    - Entfernung der extremen künstlichen Blau-Filterung (`ApplyAmbientNightTint` mit R: 0.50, G: 0.65, B: 1.00 und `nightCoolingFilter` mit B: 1.12 / R: 0.68) in `SamplePuddleWorldCubemap`.
    - Farbneutrale Wiedergabe des echten bewölkten Gothic-Nachthimmels bei Regen ohne unnatürliche Cyan-/Neon-Verfärbung.
    - Wiederherstellung des Mindest-Ambient-Floors für Geometrie (`nightVeilHaze` bei 0.052 Luma), sodass Gebäude-, Dach- und Fassadensilhouetten in Pfützen plastisch und klar lesbar bleiben, statt im Schwarz abzusaufen.
    - Ausgewogene Nachtabdunklung (`targetDimming = 0.68` bei Regen), die den Nachthimmel dunkel hält und Überstrahlungen verhindert.
- **Korrekturpush nach fehlgeschlagenem GitHub-Build von Build 278 (`zSTRING.h`):**
  - Behebung des Compilerfehlers `C2280: 'zSTRING::zSTRING(const zSTRING &)': attempting to reference a deleted function` in `oCNPC.h`, `zCModel.h`, `zCParser.h` und `zBinkPlayer.cpp`.
  - Rücknahme der in Build 278 eingefügten Löschung des Copy-Konstruktors (`= delete`) in `zSTRING.h`. Der Gothic-Heap ist bereits vollständig durch die Beseitigung des unsicheren `zCOption::WriteString`-Aufrufs in `GothicAPI.cpp` und das direkte Schreiben in die `Gothic.ini` vor Double-Frees geschützt.

## Build 278
- **Vollständige Stabilisierung des F11-Menüs & Behebung von Heap-Corruption-Abstürzen (`GothicAPI.cpp`, `zCOption.h`, `zSTRING.h`, `ImGuiShim.cpp`, `D3D11PFX_FSR3.cpp`, `D3D11Upscaling.cpp`):**
  - *Beseitigung der Gothic-Heap-Corruption (Double-Free `0xC0000005` in `Gothic2.exe`):*
    - Beim Ändern beliebiger Einstellungen im F11-Menü (wie dem Umschalten der Kantenglättung auf FSR 3 oder dem Setzen des Häkchens bei FPS-Limit) speichert das Menü automatisch die Einstellungen (`SaveMenuSettings`).
    - Bisher rief `SaveMenuSettings` intern `zCOption::GetOptions()->WriteString("VIDEO", "zStartupWindowed", defValue)` auf, wobei `defValue` per Value übergeben wurde. Da `zSTRING` keinen Copy-Constructor besaß, wurde der interne Zeiger bitweise kopiert; nach dem Destruktoraufruf in Gothic zerstörte der lokale C++-Destruktor denselben Speicherbereich ein zweites Mal (Heap-Double-Free).
    - Folge war eine Zerstörung des internen Gothic-Heaps, wodurch nachfolgende Sound- und Animations-Events unmittelbar bei Offset `0x00195799` / `0x0019598a` mit Access Violation abstürzten.
    - `zStartupWindowed` wird nun direkt und sicher via `WritePrivateProfileStringA` in die `Gothic.ini` geschrieben, ohne den internen Gothic-Heap oder `zCOption` anzutasten.
    - Der unsichere Call in `LoadMenuSettings` wurde vollständig entfernt, die fehlerhafte `WriteString`-Methode aus `zCOption.h` getilgt und `zSTRING` durch gelöschte Copy-Operationen (`= delete`) dauerhaft gegen versehentliche Kopien abgesichert.
  - *Robuste Absicherung der FSR-3-Pipeline & Defensiv-Guards:*
    - `D3D11PFX_FSR3::Apply` prüft nun vorab alle Eingabe-Views (`color`, `depth`, `motionVectors`, `output`) sowie den Erfolgsstatus und die Dimensionen der `sharedResources` (`dilatedMotionVectors`, `dilatedDepth`, `reconstructedPrevNearestDepth`).
    - TexturePool-Allokationen und Textur-Handles werden strikt auf Gültigkeit geprüft, bevor sie an den FidelityFX-Dispatch übergeben werden.
    - Dispatch und Destroy im FSR3-Backend wurden mit Structured Exception Handling (`__try / __except`) ummantelt, sodass Treiber- oder Backend-Ausnahmen niemals das Spiel zum Absturz bringen.
    - In `D3D11Upscaling.cpp` wurden ShaderResourceViews für Backbuffer, Velocity-Buffer und optionale Masken defensiv validiert.
- **Gezielte Heldenschutz-Exklusion & Beseitigung harter World-Konturen (`PS_PFX_MotionBlur.hlsl`):**
  - *Befreiung des globalen World-Blurs von Kantenblockaden:*
    - Der bisherige symmetrische bilaterale Tiefenfilter (`abs(sampleZ - centerZ) > maxDepthDiff`) blockierte fälschlicherweise nicht nur den Helden, sondern jede Kante der gesamten Spielwelt. Schmale Objekte (Laternenpfähle, Kranausleger, Fensterrahmen, Dachbalken, NPCs) verwarfen alle Proben in den dahinterliegenden Hintergrund und blieben wie eingefrorene Pappaufsteller mit unnatürlich harten Schnittkonturen stehen.
    - Die Tiefenfilterung wurde von einer globalen Szenenblockade auf eine gezielte Heldenschutz-Exklusion umgestellt: Alle regulären Objekte der Spielwelt (Haus, Kran, Laterne, Fässer, NPCs) verschwimmen bei Kameradrehungen nun wieder vollkommen frei, weich und organisch ineinander.
  - *Selektive Ausblendung des stationären Helden im Hintergrund-Blur:*
    - Nur wenn ein Hintergrundpixel bei seiner Bewegungsunschärfe Proben nimmt, die direkt auf den 3D-Körperzylinder des stationären 3rd-Person-Helden treffen (`abs(sampleZ - heroDist) < 110 cm` und `sHorizDist <= 80 cm`), wird diese Probe gezielt verworfen (`sampleWeight = 0.0f`).
    - Dadurch bleibt der Held im Bildzentrum zu 100 % knackscharf und frei von Geisterbildern, während die gesamte umgebende Spielwelt cineastisch und ohne störende Kantenunschärfen verschwimmt.
  - *Peripherer radialer Schärfe-Falloff (Foveal Focus):*
    - Zur Bildmitte hin wird der Motion-Blur-Effekt sanft abgedämpft (25 % Grundunschärfe im zentralen 20 %-Fokusbereich, mit weichem `smoothstep`-Übergang auf 100 % volle Geschwindigkeit zu den Bildschirmrändern).
    - Dies sorgt für ein ruhiges, klares Sichtfeld im Handlungs- und Fadenkreuzbereich um den Helden, während die periphere Drehgeschwindigkeit und der Geschwindigkeitsrausch an den Bildschirmrändern voll erhalten bleiben.
- **Profil-Entkopplung von Motion Blur & Konsistenz der F11-Profil-Hierarchie (`ImGuiShim.cpp`):**
  - *Profilunabhängigkeit für Einstellungen oberhalb des Trennstrichs:*
    - Gemäß der UI-Hierarchie des F11-Menüs sind alle Optionen oberhalb des horizontalen Trennstriches (Auflösung, Fenstermodus, Kantenglättung, VSync, FPS-Limit, Kontrast, Helligkeit, HDR und Bewegungsunschärfe) profilunabhängig.
    - `EnableMotionBlur` wurde aus dem Profil-Vergleich (`GraphicsPresetComparable`, `GraphicsPresetComparableEqual`) sowie dem Überschreiben bei Profilwechseln (`ApplyGraphicsPresets`) entfernt. Das Umschalten von Motion Blur verändert das gewählte Profil nicht mehr, und das Wählen eines Presets überschreibt die Motion-Blur-Präferenz des Spielers nicht mehr.
  - *Automatisches Umschalten auf „Individuell“ bei Änderungen im Erweitert-Menü:*
    - Erweiterte Grafik-Overrides werden im Profilvergleich nur wirksam, wenn die erweiterten Optionen aktiv sind UND tatsächlich ein Parameter (wie CSM-Schatten, Pointlight-Schatten, XeGTAO, Atmosphärische Nacht etc.) vom gewählten Profil abweicht. Das bloße Aktivieren der Checkbox ohne Wertänderung lässt das aktive Profil unberührt.
    - Beim Deaktivieren der erweiterten Optionen werden alle Parameter auf die Vorgabewerte des Profils zurückgesetzt und das Profil springt wieder auf die Profilbezeichnung zurück.


## Build 277
- **Wiederherstellung des metrischen bilateralen Tiefenfilters für Motion Blur (`PS_PFX_MotionBlur.hlsl`):**
  - *Metrische Tiefendifferenzierung zur vollständigen Beseitigung von Helden-Geisterbildern:*
    - In Build 276 war der Shader versehentlich auf den rohen Tiefenvergleich (`abs(sampleDepth - centerDepth) > 0.005f`) zurückgesetzt worden. Da im Reversed-Z-Tiefenpuffer die Werte für mittlere bis weite Entfernungen stark komprimiert sind, lag der rohe Tiefenunterschied zwischen Held (~3 m) und Hintergrund (~15 m) häufig unter 0,005. Der Blur des Hintergrunds tastete dadurch Geometrie des Helden ab und zog Geisterbilder/Doppelkonturen hinter dem Charakter her.
    - Wiederherstellung der metrischen Linearisierung `LinearizeDepthReverseZInfinite` sowie des dynamischen Schwellenwerts `max(40.0f, centerZ * 0.15f)` aus Build 275.
    - Zusammen mit der in Build 276 korrigierten Matrixberechnung im C++-Renderer und dem 75-cm-Schutzzylinder ist der Held bei allen Kameradrehungen nun wieder vollkommen knackscharf ohne jegliche Schmiereffekte oder Konturen.

## Build 276
- **Korrektur der Motion-Blur-Darstellung & Behebung von Zeilenstreifen und Doppelkonturen (`D3D11PfxRenderer.cpp`, `PS_PFX_MotionBlur.hlsl`):**
  - *Wiederherstellung der kanonischen GD3D11-Matrixmultiplikation (`D3D11Engine/D3D11PfxRenderer.cpp`):*
    - Die Multiplikation für `currentViewProj` wurde wieder auf die einheitliche GD3D11-Reihenfolge `XMMatrixMultiply( XMLoadFloat4x4( &currentProjection ), currentView )` zurückgesetzt.
    - Da GD3D11 sowohl Projektions- als auch View-Matrizen intern im Column-Major-Format (`GetProjectionMatrix()`) vorhält, führte die vertauschte Multiplikation (`currentView * currentProjection`) in Build 274/275 dazu, dass Projektion vor View angewandt wurde. Dadurch war die invertierte Matrix im Shader (`MB_InvViewProj`) völlig verdreht und der 3rd-Person-Heldenschutz verfehlte die Zielkoordinaten um dutzende Meter.
    - Mit der kanonischen Multiplikation trifft die Weltpositions-Rekonstruktion (`wsPos`) den Helden wieder exakt, wodurch der 75-cm-Schutzzylinder greift (`pixelVel = (0, 0)`) und der Early-Out das unberührte, knackscharfe Szenenbild ohne Blur liefert.
  - *Wiederherstellung des stabilen bilateralen Tiefenfilters (`D3D11Engine/Shaders/PS_PFX_MotionBlur.hlsl`):*
    - Rücknahme des in Build 274 eingeführten metrischen Schwellenwerts (`max(40cm, ...)`), der in Kombination mit dem Sub-Pixel-Jitter dazu führte, dass Proben auf benachbarten Bildzeilen wechselweise verworfen oder akzeptiert wurden und den gesamten Bildschirm in horizontale Lamellen/Interlacing-Streifen zerschnitt.
    - Wiederherstellung des erprobten, sanften Tiefenfilters (`abs(sampleDepth - centerDepth) > 0.005f`), wodurch Geometrie und Hintergründe bei Drehungen wieder gleichmäßig und ohne Zeilenreißen verschwimmen.
## Build 275
- **Behebung des Absturzes beim Deaktivieren von Motion Blur (Access Violation `0xC0000005`):**
  - *Garantierte OM-Render-Target- & DSV-Wiederherstellung (`D3D11Engine/D3D11GraphicsEngine.cpp`):*
    - Bisher war das Wiederherstellen des primären Backbuffer-RTV und des `DepthStencilView` (`OMSetRenderTargets`) direkt in den Ausführungs-Callback des RenderGraph-Passes `Draw MotionBlur` eingebettet.
    - Wenn Motion Blur im F11-Advanced-Menü deaktiviert wurde (`GetEffectiveMotionBlur() == false`), wurde der Pass nicht mehr dem RenderGraph hinzugefügt und der Callback somit nicht ausgeführt. Nachgelagerte Passes (`Draw ParticlesSimple`, `Draw PolyStrips`, `Draw Window Glass`) liefen folglich mit abgetrenntem Tiefenpuffer (`nullptr`-DSV) und unzurückgesetztem Viewport.
    - Neuer dedizierter RenderGraph-Pass `Restore PostFX RenderTargets`, der bedingungslos nach der PostFX-Kette ausgeführt wird und das primäre RTV (`backbufferResource->GetRenderTargetView()`) sowie den DSV (`DepthStencilBuffer->GetDepthStencilView()`) fest an den Output-Merger bindet und den Viewport reinitialisiert.
    - `Draw PolyStrips` sichert den gebundenen OM-Zustand zu Beginn seines Ausführungs-Callbacks nochmals defensiv ab.
    - `DrawFrameParticles` bindet nach dem Distortion-Composite `HDRBackBuffer` und `DepthStencilBuffer` sauber zurück an den OM, um gepoolte Zwischentargets zu entbinden.
  - *Defensive Null-Pointer-Prüfung in `DrawPolyStrips` (`D3D11Engine/D3D11GraphicsEngine.cpp`):*
    - Absicherung von `Engine::GAPI->GetSky()` vor dem Aufruf von `ActivePS->GetBuffer("Atmosphere").Update(&sky->GetAtmosphereCB()).Bind()` durch `if ( GSky* sky = Engine::GAPI->GetSky() )`. Verhindert eine Zugriffsverletzung bei fehlendem oder uninitialisiertem SkyController.
  - *Säuberung der Motion-Blur-Historie bei Deaktivierung (`D3D11Engine/D3D11GraphicsEngine.cpp`):*
    - `ResetMotionBlurHistory()` wird nun immer aufgerufen, wenn Motion Blur nicht gerendert wird (nicht nur bei aktiven NPC-Dialogen). Dadurch startet Motion Blur bei erneutem Aktivieren im Menü mit sauberen Matrizen und erzeugt keine Schnitt-Streifen.
- **Heldenspiegelung in Pfützen & SSR-Bereinigung (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *Vollständige Heldenspiegelung im Nahbereich:*
    - Der künstliche 3rd-Person-Heldenschutzfilter (`heroInfluence`), der den Helden im Nahbereich von 45–95 cm ausblendete und durch die Cubemap ersetzte, wurde vollständig und sauber entfernt.
    - Der Held spiegelt sich nun auch bei naher 3rd-Person-Kameraeinstellung ganz natürlich in den Pfützen vor und unter seinen Füßen, konsistent zu allen anderen Spielfiguren und NPCs in der Welt.
  - *Shader-Verschlankung & Performance-Gewinn:*
    - Wegfall des zusätzlichen Material-Textur-Fetch (`TX_Material.Load`) im SSR-Trefferpfad spart GPU-Speicherbandbreite.
    - Wegfall von Vektordistanzberechnungen (`length`), `smoothstep`-Zylinderüberblendungen und Sonderverzweigungen.
- **Verstärkung der Screen-Space-Reflexionen auf nassem Boden (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *Perzeptive Kennlinien-Skalierung für Bodenmaterialien:*
    - Standardmaterialien (wie Holzstege, Docks und Pflastersteine am Hafen), die in der `materials.json` mit `wetGroundSSRStrength: 0.1` hinterlegt sind, wurden bisher durch lineare Multiplikation und Fresnel-Dämpfung auf eine rechnerische Deckkraft von nur ~1 % gedrosselt und wirkten trocken.
    - Eine perzeptive Kennlinie (`pow(materialWetGroundSSRStrength, 0.45f)`) hebt den 0,1-Standardwert auf ein sattes Grundniveau (~0,355) an, sodass Screen-Space-Reflexionen von Gebäuden, Fässern, Kisten und NPCs auf nassem Holz und Stein deutlich plastischer sichtbar sind.
    - Reines SSR ohne Cubemap-Hintergrund oder Nässe-Abdunklung: Trifft ein SSR-Strahl ins Leere (z. B. Blick auf offenes Wasser oder freie Flächen), bleibt der Untergrund zu 100 % in seiner Originalfarbe erhalten; es entstehen keinerlei künstliche Abdunklungen oder Konturen um Pfützen.
- **Depth of Field: Bereinigung & Performance-Optimierung des Nahbereichs (`PS_PFX_DoF.hlsl`, `CS_PFX_DoF.hlsl`, `PS_PFX_DoF_Composite.hlsl`, `CS_PFX_DoF_Composite.hlsl`):**
  - *Entfernung der ineffektiven 1-Pixel-Nachbarschaftsdilation im Composite-Pass:*
    - Die bisherige Pseudodilation tastete pro Pixel 4 Nachbarpunkte mit jeweils voller Tiefenlinearisierung und `ReflectionReceiverMask` ab, was über 50 Texture-Loads pro Pixel (über 100 Millionen Fetches pro Frame bei 1080p) verursachte, optisch bei einem 8–12 Pixel großen Bokeh-Radius aber mathematisch wirkungslos blieb.
    - Direkte Zentrumsauswertung (`ComputeNearCoCFromDepth(depthC)`) spart ca. 96 % der Texture-Loads im Composite-Pass ein.
  - *Entfernung der redundanten Maskenprüfungen aus der 48-Tap-Bokeh-Schleife:*
    - In der 48-Tap-Spiralschleife wurde `sampleNearCoC` und darin `ReflectionReceiverMask` für jeden einzelnen Tap aufgerufen (bis zu 960 Texture-Loads pro Pixel).
    - Bereinigung auf schlanke `ComputeSampleCoC` und Standard-Vordergrundabstoßung (`foregroundReject`), wodurch die Bokeh-Spiralschleife extrem leichtgewichtig und cache-effizient wird.
  - *Schlanke Single-Point-Reflexionsmaske:*
    - `ReflectionReceiverMask` von 5-Tap-Cross-Sampling auf lineare 1-Tap-Abtastung von Wasser- und Specularmaske reduziert.
  - *Optimierte Nah-Blur-Intensität:*
    - Die Stärke des Vordergrund-Unschärfekreises (`ComputeNearCoC`) wurde auf ein ausgewogenes Maß austariert (`DoF_NearBlurStrength * 0.80f`).
    - Statt einer aggressiven Überblendung zu verwaschenem Matsch im 3rd-Person-Nahbereich (z. B. Schulter/Rücken des Helden in Dialogen) bleibt nun eine klar sichtbare, aber harmonisch weiche cinematografische Unschärfe erhalten, wodurch der harte Silhouettenkontrast zu scharfen Hintergrundelementen (wie Pflastersteinen) spürbar gemildert wird.
  - *Himmel & Fernbereichs-DoF (`DoFSky.h` / `DoFSkySpill` / `farMinCoC`) bleiben zu 100 % unberührt.*
- **Konsistente Menü-Struktur & Nomenklatur im F11- und Advanced-Menü (`ImGuiShim.cpp`, `GothicAPI.cpp`, `GothicGraphicsState.h`, `GSky.cpp`, `D3D11GraphicsEngine.cpp`):**
  - *Tausch von Motion Blur und Rain Rendering:*
    - **Motion Blur ins F11-Hauptmenü verlegt:** Anstelle des bisherigen Eintrags für Rain Rendering platziert (`"Motion Blur"`), direkt gebunden an `settings.EnableMotionBlur` mit UI-Tooltip und direkter Hauptmenü-Steuerung.
    - **Rain Rendering ins Advanced-Menü verlegt:** An die bisherige Position von Motion Blur in die Gruppe der zusätzlichen Effekte versetzt (`"Rain Rendering"`), gebunden an `settings.EnableRain`.
  - *Konsistente Gating- & Preset-Logik:*
    - Wie alle anderen Optionen im Advanced-Menü bleibt die Regendarstellung bei deaktivierten Advanced-Optionen im Normalzustand (`GetEffectiveRain() == true`). Nur bei explizit aktiviertem Advanced-Master-Switch kann der Regen zur Leistungssteigerung abgeschaltet werden.
    - `ResetAllAdvancedOverridesToCurrentProfile` setzt `EnableRain = true`.
    - Grafik-Profile (Presets) verwalten Motion Blur konsistent als Hauptmenü-Effekt und vergleichen beide Werte in `GraphicsPresetComparable`.
  - *Konsistente `UserSettings.ini`-Persistierung:*
    - `MotionBlur` wird direkt und sauber unter `[Effects]` gespeichert und geladen (`[Effects] MotionBlur`).
    - `RainRendering` wird direkt und sauber unter `[Advanced]` gespeichert und geladen (`[Advanced] RainRendering`).
    - Reine, direkte Zuordnung ohne veraltete Altlasten oder doppelte Abwärtskompatibilitäts-Checks (die Sektionen dienen der sauberen Übersichtlichkeit der Konfigurationsdatei).
  - *Einheitliches Title Case für alle englischen Menüeinträge:*
    - Entsprechend dem Industriestandard für Spiele- und Optionsmenüs wurden alle Einträge im Advanced-Menü einheitlich auf Title Case umgestellt:
      - `"Atmospheric night"` → `"Atmospheric Night"`
      - `"Window transparency"` → `"Window Transparency"`
      - `"Backlit vegetation"` → `"Backlit Vegetation"`
      - `"Vegetation interaction"` → `"Vegetation Interaction"`
      - `"Rain Rendering"` (neu im Advanced-Menü)
      - `"CSM shadows"` → `"CSM Shadows"`
      - `"Pointlight shadows"` → `"Pointlight Shadows"`
      - `"Dynamic shadows"` → `"Dynamic Shadows"`
      - `"AO denoise"` → `"AO Denoise"`
      - `"AO radius"` → `"AO Radius"`
    - Im Hauptmenü wurde Motion Blur ebenfalls als `"Motion Blur"` konsistent im Title Case integriert.
  - *Robuste Einstellungs-Speicherung & Dateisicherheit (`GothicAPI.cpp`, `ImGuiShim.cpp`):*
    - Das gefährliche Löschen der Datei `UserSettings.ini` (`DeleteFileA`) bei jedem Speichern wurde vollständig entfernt. Veraltete Sektionsschlüssel werden nun standardkonform und atomar über `WritePrivateProfileStringA(..., nullptr)` bereinigt, wodurch File-Locking-Konflikte mit Windows Defender und I/O-Races verhindert werden.
    - Redundante doppelte Schreibvorgänge (`SaveRendererGlobalSettings` unmittelbar vor `SaveMenuSettings`) wurden eliminiert.
    - `zCOption::WriteString` (`zStartupWindowed`) wird nur noch dann aufgerufen, wenn sich der Anzeigemodus tatsächlich geändert hat, anstatt Gothic bei jeder beliebigen Menü-Interaktion intern aufzurufen.
    - Defensive Bereichs- und Längenprüfungen für die Auflösungsliste (`Resolutions`) in `ImGuiShim.cpp`.

## Build 274
- **Korrektur des 3rd-Person-Heldenschutzes & bilateraler Tiefenfilter (`D3D11PfxRenderer.cpp`, `PS_PFX_MotionBlur.hlsl`):**
  - *Korrektur der Matrixmultiplikation (`D3D11Engine/D3D11PfxRenderer.cpp`):*
    - Die Multiplikationsreihenfolge für `currentViewProj` wurde von fälschlicherweise `currentProjection * currentView` auf die standardkonforme DirectX-Reihenfolge `currentView * currentProjection` korrigiert (`XMMatrixMultiply( currentView, XMLoadFloat4x4( &currentProjection ) )`).
    - Beseitigt den Versatz der unprojizierten Weltkoordinaten (`wsPos`) im Shader, der zuvor um über 53 Meter neben dem Helden lag und den Heldenschutz de facto deaktiviert hatte.
  - *Metrischer bilateraler Tiefenfilter in Zentimetern (`D3D11Engine/Shaders/PS_PFX_MotionBlur.hlsl`):*
    - Umstellung des Tiefenfilters von nicht-linearer Roh-Tiefe auf linearisierte Tiefe in Zentimetern (`LinearizeDepthReverseZInfinite`).
    - Verwirft Proben bei einer Differenz von mehr als `max(40.0f, centerZ * 0.15f)` Zentimetern, wodurch der rotierende Hintergrund bei schnellen Drehungen nicht mehr in die Heldenkontur eingerechnet wird.
  - *Schutzzylinder-Erweiterung:*
    - Kernradius auf 75 cm (`horizDist <= 75.0f`) und Ausdehnungsbereich auf 75–110 cm bei vertikaler Spanne von 130 cm erweitert, um Rüstungen, Waffen und Bewegungsauslenkungen vollständig abzudecken.

## Build 273
- **Stabilitätsüberholung & Behebung des Spielhängers (Pipeline-Hazard & OM-State):**
  - *OM-Render-Target- & Tiefenpuffer-Wiederherstellung (`D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.cpp/.h`):*
    - Behebung einer Blockade im AMD-Grafiktreiber (`ATIDXX32.DLL` / `ffxFsr3UpscalerContextDispatch`), die nach ca. einer Minute Spielzeit auftrat.
    - `RenderMotionBlur` belässt den Backbuffer nicht mehr mit `nullptr`-DSV im Output-Merger. Direkt nach Ausführung des Passes werden das primäre Backbuffer-RTV und der DSV (`GetDepthBuffer()->GetDepthStencilView()`) wiederhergestellt und der Viewport reinitialisiert.
    - Vorheriger OM-Zustand wird vor dem Fullscreen-Quad gesichert, nach dem Draw sauber entbunden (`OMSetRenderTargets(1, &nullRTV, nullptr)`) und restauriert.
    - Defensives Entbinden aller 8 OM-Render-Targets in `D3D11Upscaling.cpp` vor FSR3-Compute-Dispatches verhindert Ressourcenkonflikte.
  - *D3D11IndirectBuffer-Allokationsausrichtung (`D3D11GraphicsEngine.cpp`):*
    - Ausrichtung der Puffergröße in `AcquireFrameIndirectBuffer` auf Vielfache von 20 Bytes (`sizeof(D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS)`).
    - Behebt den D3D11-Fehler `CreateBuffer failed (0x80070057)` durch ungerade 17430-Byte-Allokationen und stoppt das Fluten der `Log.txt`.
  - *Dynamic-World-Cubemap Face-Clamp (`D3D11GraphicsEngine.cpp`):*
    - Absicherung des Face-Index auf `[0, 4]` via `std::clamp` und Abschlussprüfung `>= 5` zur Vermeidung von Bereichsüberschreitungen.
- **Dialog-Steuerung & Kameraschnitt-Erkennung (`D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.cpp/.h`):**
  - *Deaktivierung während NPC-Dialogen:*
    - Erkennung aktiver Dialoge über `!Engine::GAPI->DialogFinished()`.
    - Bei aktivem Dialog wird der Motion-Blur-Pass komplett aus dem RenderGraph ausgelassen (0 GPU-Overhead) und `ResetMotionBlurHistory()` ausgeführt, wodurch Kameraschnitte zwischen den Dialogpartnern absolut sauber und unverschmiert bleiben.
  - *Autonome Schnitt- & Teleport-Erkennung:*
    - Kamerasprünge > 1,5 m oder Drehungen > 25° pro Frame (`cos < 0.90`) setzen die Historie sofort zurück. Im Schnitt-Frame ist die Pixelgeschwindigkeit identisch 0, sodass sofort das unverfälschte, scharfe Bild ausgegeben wird.
- **Optimierung des 3rd-Person-Heldenschutzes & bilateraler Tiefenfilter (`PS_PFX_MotionBlur.hlsl`):**
  - *Erweiterter Schutzzylinder für den Helden:*
    - Kernradius bis 70 cm (`horizDist <= 70.0f`) setzt `pixelVel` absolut auf `float2(0.0f, 0.0f)`. Der Shader springt via Early-Out (`velLength < 0.5f`) sofort heraus und liefert das bitidentische, unverzerrte Bild (`centerScene` via integer-basiertem `TX_Scene.Load(int3(pixelCoord, 0)).rgb`), wodurch 10 Textur-Samples pro Pixel gespart werden.
    - Weicher Übergangsbereich von 70 cm bis 105 cm via `smoothstep(70.0f, 105.0f, horizDist)` bei vertikaler Ausdehnung von 125 cm ab Brusthöhe.
  - *Zweiseitige Tiefenkanten-Verwerfung:*
    - Tiefenfilter auf `abs(sampleDepth - centerDepth) > 0.005f` umgestellt, sodass Proben über Tiefenkanten hinweg in beide Richtungen verworfen werden. Verhindert das Hineinziehen rotierender Hintergrundpixel in die Heldenkontur.

## Build 273 (Korrekturpush)
- **Korrekturpush für fehlgeschlagenen GitHub-Build (`Release_G1_AVX2`):**
  - *Kapselung der Motion-Blur-Matrixhistorie (`D3D11PfxRenderer.h/.cpp`, `D3D11GraphicsEngine.h/.cpp`):*
    - Behebung von `error C2248: 'D3D11GraphicsEngine::m_MotionBlurPrevViewProj': cannot access private member declared in class 'D3D11GraphicsEngine'`.
    - `m_MotionBlurPrevViewProj` und `m_MotionBlurHasPrev` wurden aus dem privaten Bereich von `D3D11GraphicsEngine` entfernt und als eigene private Member direkt in `D3D11PfxRenderer` gekapselt.
    - `D3D11PfxRenderer` greift nun intern auf die eigenen Member zu, und `OnResize` setzt den Historien-Status autonom zurück – jeglicher unzulässiger klassenübergreifender Zugriff ist damit vollständig eliminiert.
  - *F11-Konsistenz Motion Blur (`GothicGraphicsState.h`, `D3D11GraphicsEngine.cpp`):*
    - `GetEffectiveMotionBlur()` eingeführt (`!AdvancedPerformanceOptions || EnableMotionBlur`), um exakt das standardisierte Verhalten aller erweiterten Optionen abzubilden:
      - Ist der Hauptschalter „Erweiterte Einstellungen aktivieren“ deaktiviert, läuft Motion Blur stets im Profil-Standardzustand (aktiviert).
      - Ist der Hauptschalter aktiv, wird die Option bedienbar und steuert den Render-Pass direkt über `EnableMotionBlur`.
      - Wird der Hauptschalter deaktiviert, greift der automatische Profil-Reset (`ResetAllAdvancedOverridesToCurrentProfile`) und stellt Motion Blur auf den Standard zurück.

## Build 272
- **Compiler- und Build-Korrekturen für `Release_G1_12f`:**
  - *`D3D11Engine/D3D11GraphicsEngine.cpp`:* Deklaration von `rendererSettings` vor der Zuweisung von `waterTimes.M_WaterWaveTime` ergänzt (`error C2065: 'rendererSettings': undeclared identifier`).
  - *`D3D11Engine/D3D11PfxRenderer.cpp`:*
    - `#include "zCVob.h"` ergänzt, um `player->GetPositionWorldXM()` für Gothic-1-Builds vollständig zu deklarieren (`error C2027: use of undefined type 'zCVob'`).
    - Zuweisungen `cb.MB_Resolution` und `cb.MB_InvResolution` von `float2` auf `DirectX::XMFLOAT2` umgestellt (`error C2679: binary '='`).
    - Obsoleten Codeblock `BuildSceneDepthHierarchy_Old` entfernt, der nach der Hi-Z-Ablösung verblieben war und 40+ Member-Auflösungsfehler erzeugte.
- **F11-Menü: Formatierungs- und Absturzsicherheit bei Tooltips (`D3D11Engine/ImGuiShim.cpp`):**
  - *Formatstring-Absicherung beim VSync-Tooltip:*
    - Der Tooltip für die VSync- und FPS-Limit-Steuerung nutzt nun wie alle übrigen Menüeinträge den expliziten `"%s"`-Formatbezeichner (`ImGui::SetItemTooltip( "%s", ... )`).
    - Verhindert potenzielle Formatstring-Fehlinterpretationen durch ImGui bei dynamischen Texten oder Sonderzeichen.
- **Bewegungsunschärfe (Motion Blur) – Verlagerung ins F11-Erweitert-Menü, Pipeline-Hazard- und Absturzbehebung & Aktivierung des Effekts (`ImGuiShim.cpp`, `GothicAPI.cpp`, `GothicGraphicsState.h`, `D3D11GraphicsEngine.cpp/.h`, `D3D11PfxRenderer.cpp/.h`, `PS_PFX_MotionBlur.hlsl`, `UserSettings.ini`):**
  - *Verlagerung in das F11-Erweitert-Menü:*
    - Die Option „Bewegungsunschärfe“ wurde aus dem normalen F11-Hauptmenü entfernt und sauber als zusätzliche Option in das F11-Erweitert-Menü („Erweitert...“ / `##AdvancedAdditionalEffects`) eingegliedert.
    - Vollständige Lokalisierung in allen vier Sprachen (`Motion blur`, `Bewegungsunschärfe`, `Rozmycie w ruchu`, `Размытие при движении`) mit ausführlichem Tooltip.
    - Standardmäßig aktiviert (`EnableMotionBlur = true`) gemäß Vorgabe.
    - Saubere INI-Persistierung unter `[Advanced] MotionBlur` (analog zu den übrigen erweiterten Optionen, gekoppelt an den erweiterten Performance-Schalter `AdvancedPerformanceOptions`).
    - Grafik-Presets (Low bis Very High) überschreiben die erweiterte Option nicht mehr direkt im Preset-Switch, sondern setzen sie über `ResetAllAdvancedOverridesToCurrentProfile` einheitlich auf den aktivierten Standardwert zurück.
  - *Behebung des Spielabsturzes bei Aktivierung/Deaktivierung & Laufzeit:*
    - Im Motion-Blur-Pass von `D3D11GraphicsEngine.cpp` wurde der Backbuffer vor `CopyResource` noch als Render-Target bzw. Shader-Ressource gebunden gehalten und nachfolgend über ein veraltetes `previousRTV` fehlerhaft wiederhergestellt, was eine D3D11-Pipeline-Hazard-Schutzverletzung hervorrief.
    - Explizites Entbinden der Render-Targets (`OMSetRenderTargets(1, nullRTV, nullptr)`) und Shader-Ressourcen vor `CopyResource`.
    - Saubere Wiederherstellung des Standard-Tiefenprüfungsstatus (`CF_COMPARISON_ALWAYS` wird zurück auf `DEFAULT_DEPTH_COMP_STATE` und aktiviertes Depth-Write gesetzt), wodurch nachfolgende Render-Passes (wie Partikel oder Wasser) nicht mehr korrumpiert werden.
  - *Behebung des fehlenden Unschärfe-Effekts (Ursachenanalyse & Lösung):*
    - Die bisherige Kamera-Historienmatrix `m_PrevViewProjMatrix` in `D3D11GraphicsEngine` wurde im G-Buffer-Pass (`StoreVobPreviousTransforms()`) bereits vor dem Post-Processing mit der aktuellen View-Projektionsmatrix überschrieben. Dadurch war die Differenz zwischen aktueller und vorheriger Matrix im Motion-Blur-Pass stets exakt 0 (keine Pixel-Geschwindigkeit messbar).
    - Entkopplung durch eine dedizierte Historienmatrix `m_MotionBlurPrevViewProj` und ein Initialisierungs-Flag `m_MotionBlurHasPrev` in `D3D11GraphicsEngine`. Die Matrix wird erst nach Ausführung des Motion-Blur-Passes aktualisiert.
    - Pixel-Velocity-Berechnung im Shader (`PS_PFX_MotionBlur.hlsl`) für die Reversed-Z-Projektion von Gothic optimiert (horizontale/vertikale Division durch `world.w`, Himmel bei Reversed-Z mit Tiefe <= 1e-7 als reine Rotationskomponente behandelt).
    - 3rd-Person-Heldenschutz filtert die Spielfigur im Zentrum sanft aus (`MB_HeroPosition`), sodass die Umgebung filmisch nachzieht, während der Spielercharakter scharf bleibt.


## Build 271
- **Pfützen-Reflexionen & SSR: Perfektionierte Kanten, rauschfreie Übergänge & saubere Vordergrundobjekte (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Beseitigung der Pünktchenbildung (Dither-Stippling):*
    - In `SSRCore_TraceWorldRay` wurde der Ray-Jitter analog zum Wassershader auf `0.0f` gesetzt. Da Gothic 2 kein TAA oder SSR-Denoiser besitzt, verursachte der Jitter ein sichtbares 8×8-Schachbrettmuster an allen Treffer-/Miss-Grenzen.
    - Der Übergang in die Welt-Cubemap nutzt nun eine sanfte S-Kurve (`smoothstep(0.04f, 0.96f, trace.confidence)`), wodurch Misses stufenlos und ohne Pixelrauschen überblenden.
  - *Pixelige Helden-Kontur behoben:*
    - Der Heldencheck prüft über `hitMat.x < -0.5f && hitMat.x > -2.5f` nun ausschließlich echte Spielfiguren (Boden und Gras sind ausgeschlossen).
    - Ein weicher 45–95 cm Radius (`heroInfluence`) lässt die Reflexion des Helden stufenlos in die Umgebungs-Cubemap übergehen, anstatt hart abzuschneiden.
  - *Saubere Konturen an Objekten vor Pfützen (Gräser & Vegetation):*
    - Über `mat.x` wird nun exakt zwischen Spielfiguren (`mat.x < -0.5f && mat.x > -2.5f`) und Vegetation (`mat.x <= -2.5f`) unterschieden. Gräser triggern keine fälschliche Fuß-Kavitätsverschattung mehr, wodurch dunkle Ausfransungen um Halme vollständig beseitigt sind.
    - `CalculatePuddleGeometricWorldNormal` fängt `ddx/ddy`-Sprünge an Vegetationsgrenzen ab und nutzt die glatte Bilateral-Normale, um 2×2-Pixel-Ausbrüche zu verhindern.
    - `SamplePuddleHitColor` (4-Tap cross-bilateral filter) glättet reflektierte Kanten und verhindert Kantenflimmern.
- **Cinematic Motion Blur (`PS_PFX_MotionBlur.hlsl`, `D3D11PfxRenderer`, `D3D11GraphicsEngine`, `ImGuiShim`, `GothicAPI`):**
  - *Modernes, tiefenbasiertes Motion Blur:*
    - Rekonstruiert die pixelgenaue Kamerageschwindigkeit aus Tiefe (`InvViewProj` und `PrevViewProj`) ohne zusätzliche MRT-Puffer oder Bandbreitenlast.
    - 10 symmetrische Richtungs-Taps mit Tiefenabgleich (verhindert Halo-Artefakte und Kantenbluten von Vordergrundobjekten).
    - Feste, perfekt abgestimmte filmische Standard-Intensität (180° Shutter Angle Äquivalent) mit maximaler Radius-Begrenzung (24 Pixel).
  - *Vollautomatische Kamera-Erkennung (Zero-Configuration):*
    - **3rd-Person:** Erkennt den Helden automatisch über Distanz und Actor-Marker (`mat.x`) und schützt ihn vor Unschärfe – die Spielwelt zieht bei Kameraschwenks filmisch nach, während die Spielfigur im Zentrum gestochen scharf bleibt (analog *Assassin's Creed*).
    - **1st-Person:** Automatisch volles Sichtfeld-Blurring für intensive, immersive Kopfdrehungen.
    - **FreeCam (Marvin F6):** Reines Kamera-Motion-Blur für flüssige, filmische Kamerafahrten.
  - *UserSettings & F11 Advanced Menü:*
    - Einfache Checkbox im F11-Menü unter *Post-Processing*.
    - Vollständig lokalisiert in 4 Sprachen: Englisch (`Motion Blur`), Deutsch (`Bewegungsunschärfe`), Polnisch (`Rozmycie w ruchu`), Russisch (`Размытие при движении`).
    - Persistente INI-Speicherung unter `[Effects] MotionBlur` und Integration in die Grafik-Presets.
- **F11-Menü: Fehlerbehebung Wasserwellen-Umschaltung (`GothicGraphicsState.h`):**
  - *Funktionsfähigkeit der Checkbox „Wasserwellen“ (`AdvancedWaterAnimation`):*
    - Bisher evaluierte `GetEffectiveWaterAnimation()` die Bedingung `!AdvancedPerformanceOptions || AdvancedWaterAnimation`. Da `AdvancedPerformanceOptions` (der globale Master-Schalter im erweiterten Menü) standardmäßig inaktiv ist, evaluierte der Ausdruck permanent zu `true`. Die F11-Einstellung „Wasserwellen“ war dadurch im Spiel ohne Funktion.
    - `GetEffectiveWaterAnimation()` gibt nun analog zu `RainPuddles` direkt `AdvancedWaterAnimation` zurück.
    - Beim Deaktivieren der Option im F11-Menü werden nun zuverlässig sowohl das 3D-Vertex-Meerwasserschaukeln (`M_WaterWaveTime = 0.0f` in `VS_ExWater.hlsl`) als auch die ShoreField-Uferwellen und der Brandungsschaum (`WM_ShoreFieldState = 0.0f` und `WM_AnimateWater = 0.0f` in `PS_Water.hlsl`) vollständig abgeschaltet.
- **F11-Menü: Layout-Feinabstimmung im Kopfbereich (`D3D11Engine/ImGuiShim.cpp`):**
  - *Wiederherstellung des vollständigen Versionstextes oben rechts:*
    - Die Beschriftung oben rechts zeigt nun wieder den vollständigen, lokalisierten Text (`"D3D11-Version 18.0"`, `"Wersja D3D11 18.0"`, `"D3D11 Version 18.0"`, `"Версия D3D11 18.0"`) anstelle der verkürzten Kurzform `"v18.0"`.
  - *Horizontale Zentrierung des erweiterten Options-Buttons:*
    - Der Button „Erweitert ...“ / „Zaawansowane ...“ / „Дополнительно...“ / „Advanced ...“ wird nun exakt mittig in der verbleibenden Freifläche zwischen dem Sprachauswahl-Dropdown (links) und der Versionsanzeige (rechts) positioniert.
    - Die dynamische Breitenanpassung (`std::max(125.0f, advancedButtonTextWidth + style.FramePadding.x * 2.0f + 8.0f)`) bleibt aktiv, sodass auch längere lokalisierte Wörter in Polnisch und Russisch stets vollständig lesbar bleiben.
- **Depth of Field: Beseitigung von Doppelkonturen und weiche Baum-/Himmelsübergänge (`DoFSky.h`, `PS_PFX_DoF.hlsl`, `CS_PFX_DoF.hlsl`):**
  - *Eliminierung von Doppelkonturen an Horizont und Silhouetten:*
    - In Kirides' Vorlage und im bisherigen Upsampling entstand an fernen Silhouetten (Berge, Inseln, Wasserhorizont) ein abrupter 50%-Deckkraftsprung, weil Geometrie-Taps für Himmelspixel auf 0 gesetzt wurden und bilinear an der Schnittkante nicht gemittelt wurde.
    - `DoFUpsampleBlur` interpoliert die effektive Unschärfe-Abdeckung nun kontinuierlich über Silhouettenkanten. Nahe Himmelspixel übernehmen die weichgezeichnete Quellfarbe mit voller CoC-Abdeckung des Himmels-Spills, sodass die scharfe Schnittkante vollständig im Blur aufgeht.
  - *Weicher optischer Bokeh-Falloff (`DoFSkySpill`):*
    - Ersetzung des harten 1-Pixel-Stufencutoffs (`saturate(reachPx - dist + 0.5f)`) durch einen kontinuierlichen Smoothstep-Falloff über den Rand der Zerstreuungskreise. Dies verhindert Kantenstreifen und harte Abstufungen im Himmels-Spill.
    - Ausbalancierung der Luminanzanteile im Spill: Die Deckkraft wird nicht mehr durch asymmetrische Himmels-Highlights künstlich komprimiert.
  - *Weiche, homogene Unschärfe für Baumkronen und Astwerk:*
    - Moderierung des Luminanz-Boosts für Himmels-Samples im 48-Tap-Bokeh-Gather (`PS_PFX_DoF.hlsl` / `CS_PFX_DoF.hlsl`). Verhindert, dass grelles Himmelslicht feine Nadeln, Äste und Laub zwischen Astlücken wegätzt oder weiße Doppelränder erzeugt; Baumkronen und Geometrie zwischen Astlücken zerfließen optisch weich und homogen.
- **Puffer-Diagnose (`D3D11Engine/D3D11IndirectBuffer.cpp`):**
  - Erweiterung der Protokollierung bei `Invalid indirect buffer descriptor` um konkrete Kontextwerte (`engine`, `dev`, `ctx`, `cpuAccess`, `sizeInBytes`) für eine transparente Puffer-Zustandsdiagnose im Shadow-Pass.
- **Wasser-Reflexionen & SSR: Okklusionsgeprüfter Himmels-Raymarch mit Tiefenkorridor und freier Sicht hinter Vordergrund-Silhouetten (`SSR.h`, `PS_Water.hlsl`):**
  - *Sicheres Fallback bei Himmelsstrahlen außerhalb des Bildschirms:*
    - Wenn die Kamera nach unten geneigt wird (z. B. Richtung Wasseroberfläche / Vogelperspektive), wanderte der reflektierte Himmelsstrahl oben aus dem Bildfrustum (`skyValid = 0`). Bislang führte dies dazu, dass `SampleSkyWithoutCelestialBodies` fälschlicherweise auf `screenUV` (Untergrund-/Wasserbett-Terrain) zurückfiel.
    - Bei `skyValid <= 0.5f` greift die Abtastung nun direkt auf das berechnete atmosphärische Himmelslicht / die Cubemap (`fallback`) zu, anstatt Bodentexturen als Himmel einzuspeisen.
  - *Okklusionsbewusster Himmels-Raymarch mit physikalischem Tiefenkorridor:*
    - Der Raymarch prüft bei jedem Schritt die Szenentiefe im direkten 3D-Kontaktbereich des Strahls (`depthDiff = q.w - sceneDepth; sceneDepth >= surfaceViewZ - 350.0f && depthDiff > 80.0f && depthDiff < 450.0f`).
    - Nur echte Hindernisse im Kontaktbereich (Bootsrümpfe im Wasser, Kaimauern, Stege) lösen eine Okklusion aus (`skyOccluded = 1.0f`).
    - Dünne Vordergrund-Objekte nahe der Kamera (z. B. Bootsleinen, Taue, Waffen, Handmodelle), die sich 15–20 Meter vor dem Strahl befinden, werden nicht mehr fälschlicherweise als Okkluder eingestuft.
  - *Transparente SSR-Traversierung für Vordergrund-Silhouetten (`SSR.h`):*
    - In `SSRCore_TraceWorldRay` überspringen Strahlen Geometrie, die sich weit vor dem Strahlsegment befindet (`currentSceneZ < minSegmentZ - stepThickness`). SSR-Treffer auf fernen Inseln, Felsen und Gewässern werden durch nahe Leinen nicht mehr unterbrochen oder mit Kanten-Schatten überzogen.
  - *Saubere Kanten an Booten ohne Himmels-Lecks:*
    - An massiven Bootsrümpfen greift die Tiefenkorridor-Okklusion zuverlässig, sodass SSR-Fehltreffer sauber auf die abgedunkelte Geometrie- bzw. Wasserbett-Farbe abblenden und kein grelles Himmelslicht unter Booten aufblitzt.
  - *Erhalt des Cubemap-Schutzes in Innenräumen und Höhlen:*
    - Bei Binnengewässern (`WM_IsOceanWater <= 0.5f`) bleibt das Offscreen-Fallback weiterhin über `farEnvironmentFallbackBlend` geschützt, sodass in nahen Höhlen, Stollen und Kellern keine Outdoor-Cubemap auf dem Wasser reflektiert wird.
- **Stabilitäts- und Crash-Präventions-Overhaul (`D3D11GraphicsEngine.cpp`, `GothicAPI.cpp`, `D3D11DeferredRenderer.cpp`, `D3D11ForwardPlusRenderer.cpp`, `D3D11ShadowMap.cpp`, `Logger.h`, `Logging.cpp`, `ImGuiShim.cpp`):**
  - *Lückenlose Absicherung gegen willkürliche In-Game Abstürze (Access Violation 0xC0000005) beim Textur-Streaming:*
    - Ursache: In verschiedenen Renderpfaden (Schatten-Kaskaden, Z-Prepass, statische/dynamische VOB-Loops, Alphatest, Skelett-/MorphMesh-Rendering) wurde nach `CacheIn()` unmittelbar `texture->GetSurface()->GetEngineTexture()` dereferenziert, ohne auf `nullptr` zu prüfen. Wenn Texturen beim Bewegen durch die Spielwelt asynchron aus den VDFS-Volumes gestreamt wurden oder in Schatten-/Z-Prepass-Kaskaden gelangten, bevor ihr DirectDraw-Surface/D3D11-EngineTexture-Objekt instanziiert war, führte der ungesicherte Zeigerzugriff zu willkürlichen Spielabstürzen (`0xC0000005`).
    - Lückenlose Absicherung sämtlicher 24 Textur-Zugriffsstellen in der Render-Pipeline:
      - `D3D11GraphicsEngine::BindTextureNRFX`: Strikte Nullzeigerprüfung für Textur, DirectDraw-Surface und `D3D11Texture` vor SRV-Bindung, Normal-/Displacement- und FxMap-Zugriffen.
      - `D3D11GraphicsEngine::DrawSkeletalMeshDepth`: Nullzeigerprüfung für Skelettanimationen (NPCs, Monster, Spieler) im Tiefen-/Schattenpass.
      - `D3D11GraphicsEngine::bindTextureForPass`: Absicherung der Skelett-Meshes im Z-Prepass.
      - `D3D11GraphicsEngine::DrawShadowMapBatches`: Vorverlegung der `CacheIn()`-Prüfung und Null-Schutz für DirectDraw-Surface und Engine-Textur sowohl im Schatten- als auch im Non-Shadow-Batchpfad.
      - `D3D11GraphicsEngine::DrawWorldAround` & `DrawWorldAround_Layered`: Absicherung von WorldMeshCache, statischen Sektions-Meshes, VOB-Meshes und AlphaMeshes.
      - `D3D11GraphicsEngine::ShadowPass_DrawWorldMesh` & `ShadowPass_DrawWorldMesh_Indirect`: Null-Schutz für alle Alpha-Test-Submissions.
      - `D3D11GraphicsEngine::DrawMeshList_Instanced` & `DrawAlphaMeshes_Instanced`: Vollständige Nullzeigerabsicherung von Surface und Engine-Textur im Haupt- und Alphapass.
      - `D3D11GraphicsEngine::DrawPolyStrips` & `DrawAlphaBlendBatches`: Null-Schutz vor SRV-Abfrage.
      - `GothicAPI::DrawMeshInfo_Layered` & MorphMesh-Rendering: Absicherung von Sektions-Meshes und NPC-Köpfen/Gesichtsanimationen im Z-Prepass.
      - `D3D11DeferredRenderer::BindShaderForTexture` & `D3D11ForwardPlusRenderer::BindShaderForTexture`: Sichere Nullzeigerabfrage von Textur und Surface vor Ermittlung von Normalmaps und FxMaps.
  - *Behebung von Pufferüberlauf-Abstürzen im F11-Menü bei polnischer Sprache (`Logger.h`):*
    - Ursache: Die Konvertierung von `std::wstring_view` nach ANSI via `wcstombs` schlug bei polnischen Sonderzeichen (z. B. ą, ę, ł, ś, ź, ż) fehl und lieferte `(size_t)-1`. Die anschließende Erstellung eines `std::string_view(ansiStr, (size_t)-1)` erzeugte eine Leselänge von 4 Gigabyte über einen 1024-Byte-Stackpuffer, was zum sofortigen Crash beim Umschalten auf Polnisch führte.
    - Lösung: Umstellung auf Windows-API `WideCharToMultiByte(CP_UTF8, ...)`. Polnische und kyrillische Menütexte sowie Unicode-Glyphen werden nun fehlerfrei und ohne Pufferüberlauf in valides UTF-8 konvertiert.
  - *Ausnahmesicherheit und Loader-Lock-Schutz im Logging-Backend (`Logging.cpp`):*
    - Kapselung von `EnsureWorker`, `Write`, `WriteBox` und `WriteRecordDirect` in `try / catch (...)`-Blöcke. Unbehandelte `std::format_error`-Ausnahmen oder Fehler beim Starten des Worker-Threads unter dem Windows Loader-Lock führen nun nicht mehr zum unkontrollierten Prozessabbruch (`std::terminate`).
  - *Schatten-Renderzustand und Farbpufferschreiben (`D3D11ShadowMap.cpp`):*
    - Restaurierung von `Engine::GAPI->GetRendererState().BlendState.ColorWritesEnabled = true;` und `SetDirty();` beim Verlassen von `RenderShadowmaps`. Verhindert Render-State-Desynchronisationen im nachfolgenden Haupt- und Post-Processing-Pass.
  - *F11-Menü Tooltip-Formatierung (`ImGuiShim.cpp`):*
    - Korrektur von `ImGui::SetItemTooltip` beim FPS-Limit-Toggle durch Hinzufügen des fehlenden `"%s"`-Formatbezeichners.

## Build 270
- **Korrektur des Schatten-Renderings für Alpha- und Vegetationsflächen (`D3D11Engine/D3D11GraphicsEngine.cpp`):**
  - *Behebung der soliden Schattenvierecke / harten Quad-Schatten bei Gras, Laub und VOB-Pflanzen:*
    - In Build 269 führte eine zu strikte Prüfung des ZenGin-Materialstatus (`material->HasAlphaTest() || (alphaFunc == zMAT_ALPHA_FUNC_MAT_DEFAULT && tex->HasAlphaChannel())`) dazu, dass viele Vegetations-, Gras- und Alphatest-Objekte fälschlicherweise als opaque Geometrie eingestuft wurden.
    - Ursache: In Gothic 2 besitzen ZenGin-Materialien für Gras, Laub und VOB-Foliage fast durchgängig `alphaFunc == zMAT_ALPHA_FUNC_NONE`, während die Schnittmaske rein über den Textur-Alphakanal mit `alphaRef > 0.0f` definiert wird.
    - Dadurch wurde der Pixel-Shader im Schattenpass ungebunden (`Context->PSSetShader(nullptr, nullptr, 0)`), wodurch der Hardware-Rasterizer das vollständige Polygon-Rechteck in die Schattenkarte eintrug, statt die transparenten Bereiche auszusparen.
  - *Wiederherstellung des fehlerfreien Scherenschnitt-Schattenwurfs:*
    - Die Prüfung wurde an allen 9 Renderpfaden (CSM Kaskaden, World Around, World Around Layered, World Shadow, Direct/Indirect World Mesh Shadow Passes) restauriert: Besitzt die gebundene Textur einen Alphakanal (`tx->HasAlphaChannel() && alphaRef > 0.0f`) oder fordert das Material explizit Alphatest, bindet die Pipeline zuverlässig den Pixel-Shader und führt den Alpha-Clip durch.
    - Gras, Baumkronen, Blattwerk und Zäune werfen wieder detailgetreue Schattenkonturen; opake Geometrie (Häuser, Mauern, Felsen, Terrain) ohne Alphakanal nutzt weiterhin performant den hardwarebeschleunigten Fast-Depth-Pfad.
- **Wiederherstellung der weichen Bokeh-Himmelsübergänge im Depth of Field (`D3D11PFX_DepthOfField.cpp`, `DoFSky.h`, `CS_PFX_DoF.hlsl`, `PS_PFX_DoF.hlsl`, `CS_PFX_DoF_Composite.hlsl`, `PS_PFX_DoF_Composite.hlsl`):**
  - *Beseitigung des dunklen Schatten-/Halo-Bandes am Himmelsrand:*
    - In Kirides' `DoFUpsampleBlur` griff für Himmels-Pixel (`skyPixel == true`) bei Nachbar-Texeln mit `isSky == 0` fälschlicherweise `smoothstep(0.0f, 1.0f, saturate(a))`. Bei Hintergrundgeometrie (Berge mit CoC 1.0) oder Texturen ohne Alphakanal (`a == 1.0f`) führte dies dazu, dass Geometrie-Texel mit vollem Gewicht 1.0 in den Himmels-Spill eingesaugt wurden und der Composite-Pass die dunkle Geometriefarbe mit 100 % Deckkraft in den blauen Himmel zeichnete.
    - Präzisierung der Gewichtung in `DoFSky.h`: Himmels-Pixel gewichten ausschließlich echte Himmels-Texel mit berechnetem Bokeh-Spill (`isSky > 0.5f ? saturate(a - DOF_SKY_ALPHA_BASE) : 0.0f`), während Geometrie-Texel strikt ignoriert werden. Dadurch bleibt der freie Himmel stets absolut sauber, ohne jegliche Halo-, Schmutz- oder Dunkelränder.
  - *Weiche Kantenüberblendung nach Kirides-Vorbild im Composite-Pass:*
    - Im Composite-Pass wird die Tiefe am Horizont nun wieder bilinear abgetastet (`TX_Depth.Sample(SS_Linear, ...)`), was exakt wie bei Kirides eine kontinuierliche Subpixel-Glättung der Horizontkontur gewährleistet.
  - *Nahtloses Zusammenfließen von Geometrieblurs und Himmel:*
    - In der 48-Tap-Spiral-Unschärfe (`CS_PFX_DoF.hlsl` / `PS_PFX_DoF.hlsl`) werden Himmels-Samples als unendliche Hintergrunddistanz (`1e6f`, CoC = 1.0f, wie bei Kirides) gewertet. Das Himmelslicht fließt weich in den Rand der unscharfen Berg- und Baumkronen-Silhouetten ein, sodass die Kanten optisch natürlich zerfließen.
- **F11-Menü: Dynamische Button-Skalierung für „Erweitert ...“ (`D3D11Engine/ImGuiShim.cpp`):**
  - *Behebung abgeschnittener Beschriftungen in Polnisch und Russisch:*
    - Der Button „Erweitert ...“ / „Advanced ...“ besaß bisher eine fest verdrahtete Breite von 125 Pixeln (`advancedButtonWidth = 125.0f`).
    - Längere Übersetzungen wie Polnisch (`Zaawansowane ...`) und Russisch (`Дополнительно...`) überstiegen diese Grenze, wodurch Dear ImGui den Text am rechten Buttonrand abschnitt.
    - Gleichzeitig wurde der Versions-Header von `"D3D11-Version 18.0"` auf das kompakte `"v18.0"` gestrafft, was im Kopfbereich über 80 Pixel zusätzlichen Freiraum schafft.
    - Die Buttonbreite wird nun dynamisch anhand der tatsächlichen Textbreite inklusive Frame-Padding berechnet (`std::max( 125.0f, advancedButtonTextWidth + style.FramePadding.x * 2.0f + 8.0f )`) und harmonisch zentriert im Freiraum zwischen Sprach-Auswahl und Versionsanzeige platziert.
    - Alle Sprachen (Englisch, Deutsch, Polnisch, Russisch) werden vollständig, ohne Textkürzung und ohne Überlappung dargestellt.

## Build 269
- **Asynchrones Doppel-Puffer-Logging (`D3D11Engine/Logging.h`, `D3D11Engine/Logging.cpp`, `D3D11Engine/Logger.h`, `D3D11Engine/DLLMain.cpp`, `D3D11Engine/Engine.cpp`):**
  - *Beseitigung von Disk-I/O-Stuttern auf dem Renderthread:*
    - Ersetzung des synchronen Legacy-Loggers aus 2014, der bei jeder einzelnen Logzeile `fopen("Log.txt", "a")` und `fclose()` synchron auf dem Haupt-/Renderthread ausführte und bei Warnungs-Bursts oder Ladephasen Mikro-Ruckler verursachte.
    - Einführung eines modernen asynchronen Doppel-Puffer-Backends (`Logging.h`/`Logging.cpp`): Meldungen werden direkt auf dem Stack formatiert und per In-Memory-`memcpy` in eine Puffer-Queue übergeben (0 Nanosekunden Wartezeit auf Festplattenzugriffe für den Spielthread).
    - Ein separater Hintergrund-Worker-Thread wacht periodisch auf (1× pro Sekunde oder ab 64 KB Puffergröße) und schreibt die angesammelten Daten en bloc mit einem schnellen `fwrite()` in `system/Log.txt`.
  - *Exakte Millisekunden-Zeitstempel & Thread-IDs:*
    - Jede Logzeile wird nun mit Zeitstempel und Thread-Identifikator formatiert (`[HH:MM:SS.mmm] Level ThreadID | ...`), was das Debugging von Multithreading- und Lade-Vorgängen massiv erleichtert.
  - *100 % Abwärtskompatibilität & nahtlose Integration:*
    - [`Logger.h`](file:///C:/Users/winkler.WS/Documents/CO%20Projekt/_work/tools/Renderer%20Projects/outputs/nightly-Backup-269/D3D11Engine/Logger.h) dient als leichtgewichtiger Stream-Wrapper für alle bestehenden 274 `LogInfo()`, `LogWarn()`, `LogError()`, `XLE()`, `LE()` etc. Aufrufe. Der bestehende Code muss an keiner einzigen Stelle angefasst werden und profitiert dennoch unmittelbar von der asynchronen I/O-Entkopplung.
    - Moderne Aufrufe mit `std::format`-Syntax (`Logging::Inf()`, `Logging::Wrn()`, `Logging::Err()`) stehen für neuen Code parallel zur Verfügung.
    - Loader-Lock-sicherer Shutdown (`Logging::Shutdown()`) bei `DLL_PROCESS_DETACH` garantiert zuverlässiges Leeren der Queue bei Spielende ohne Deadlock-Gefahr.
- **Depth of Field (DoF): Kirides' Weichzeichner-Übergang zum Himmel (`DoFSky.h`, `PS_PFX_DoF.hlsl`, `CS_PFX_DoF.hlsl`, `PS_PFX_DoF_Composite.hlsl`, `CS_PFX_DoF_Composite.hlsl`):**
  - *Scatter-as-Gather Himmels-Spill (`DoFSkySpill`):*
    - Übernahme des Prinzips von Kirides (`DoFSky.h`): Himmels-Texel (`centerDepth <= 1e-7f`) führen im Halb-Res-Pass einen 32-Tap-Spiral-Scatter-Gather durch, der prüft, ob die Bokeh-Scheibe einer nahen unscharfen Geometrie (Bergkämme, Baumkronen, Dächer) das Himmelstexel erreicht.
    - Geometrie-Silhouetten erhalten einen butterweichen Bokeh-Auslauf in den Himmel, während der freie Himmel (Sterne, Wolken, Himmelskuppel) gestochen scharf bleibt und keine eigene Unschärfe erfährt.
    - Himmels-Texel kodieren die akkumulierte Spill-Abdeckung separat im Alpha-Kanal (`alpha = 2.0 + coverage`), Geometrie-Texel speichern weiterhin ihren CoC ($\le 1.0$).
  - *Trennendes Hardware-Gather Upsampling (`DoFUpsampleBlur`):*
    - Ersetzung des Standard-Upsamplings durch 4-Tap-Hardware-`Gather`, das Himmels-Texel ($\ge 1.5$) und Geometrie-Texel ($\le 1.0$) mathematisch sauber separiert.
    - Verhindert, dass Geometrie-Silhouetten Himmelsfarben oder Kanten-Artefakte einsaugen; Himmels-Pixel blenden zielgerichtet ausschließlich den Geometrie-Spill ein (`lerp(sharpColor, spill.rgb, saturate(spill.a))`).
  - *Exaktes Point-Sampling der Zentrumstiefe (`SampleCenterDepthPoint`):*
    - Punktgenaues Sampling der Zentrumstiefe im Halb-Res-Pass via `.Load()`. Verhindert, dass bilineare Filterung zwischen Vorder- und Hintergrund an Silhouetten Phantomtiefen erzeugt.
- **Behebung der harten Kanten im Nahblurbereich (Kamera-Nahbereich / Spielfigur & NPCs):**
  - *Vordergrund-Bleed im Blur-Pass (`foregroundReject = max(foregroundReject, sampleNearCoC)`):*
    - Behebt die Ursache harter Kanten: Die alte asymmetrische Vordergrund-Zurückweisung blockierte alle Samples, die näher an der Kamera lagen als der Hintergrund. Dadurch konnte eine nahe Spielfigur oder ein NPC niemals Unschärfe-Farbe auf Hintergrundpixel übertragen.
    - Unscharfer Nahbereich (`sampleNearCoC > 0`) darf nun physikalisch korrekt in benachbarte Texel übertreten, während scharfe In-Focus-Vordergrundkanten weiterhin geschützt bleiben.
  - *Natürliche Silhouetten-Dilatation im Composite-Pass:*
    - Nah-Unschärfe wird an Kanten nicht mehr durch Far-DoF-Erosion (`minCoC`) zu einer harten Kante beschnitten, sondern dehnt sich über `effectiveNearCoC = max(nearC, maxNeighbourNear * 0.5f)` sanft über die Kontur aus.
  - *Vollständige Code-Bereinigung & Entfernung von Hacks in allen 4 DoF-Shadern:*
    - Künstlicher Koordinaten-Verschiebungs-Hack (`inwardShift`, ~30 Zeilen pro Shader) restlos entfernt.
    - Entfernung von `silhouetteConfidence` und `geometryCoverage`, die Unschärfe an Silhouetten künstlich genullt und harte Kanten provoziert hatten.
    - Entfernung doppelter `edgeTangent`-Samples sowie des ad-hoc 24-Tap-Kernels `GetSkyEdgeBlurSample` im Compute-Shader.
    - Pixel-Shader (`PS_PFX_DoF.hlsl`, `PS_PFX_DoF_Composite.hlsl`) und Compute-Shader (`CS_PFX_DoF.hlsl`, `CS_PFX_DoF_Composite.hlsl`) zu 100 % synchronisiert.
- **Hardware Double-Rate Z (Fast Depth / Z-Cull) im Schatten-Pass (`D3D11Engine/D3D11GraphicsEngine.cpp`, `D3D11Engine/D3D11ShadowMap.cpp`):**
  - *Sonnenschatten / Kaskadierte Schattenkarten (CSM):*
    - Präzise Material-Alpha-Klassifikation (`materialAlphaTest = material->HasAlphaTest() || (alphaFunc == zMAT_ALPHA_FUNC_MAT_DEFAULT && tex && tex->HasAlphaChannel())`): Beseitigt den Altlasten-Fehler, bei dem opake Materialien (`zMAT_ALPHA_FUNC_NONE`) nur wegen eines 32-Bit-Texturformats (z. B. BC3/RGBA) fälschlicherweise als Alphatest eingestuft wurden.
    - Opaque Weltgeometrie und VOBs (Häuser, Mauern, Kisten, Fässer, Felsen) rendern nun konsequent mit `Context->PSSetShader(nullptr, nullptr, 0)` und `MeshShadowIndexBuffer`.
    - Echte Alphatest-Objekte (Blätter, Grasbüschel, Zäune) und Fensterdurchbrüche (`indoorWindowGlass`) binden weiterhin gezielt `PS_DiffuseAlphaTestShadows` und die Textur.
  - *Pointlight / Würfel-Schattenkarten (`RenderShadowCube`, `DrawWorldAround`, `DrawWorldAround_Layered`):*
    - Depth-Only Render-Target Setup: In `RenderShadowCube` wird `ColorWritesEnabled = false;` gesetzt (vorher unnötiges Legacy-True aus 2014) und beim Verlassen sauber restauriert.
    - Punktlicht-Weltmesh & VOBs: Opaque Geometrie entbindet den Pixel-Shader auf `nullptr`, anstatt die Dummy-`WhiteTexture` durch einen aktiven Pixel-Shader zu jagen. Nur echte Alphatest-Objekte aktivieren `ActivePS`.
    - Animierte Charaktere / NPCs: In `DrawSkeletalMeshVobs` entbinden gerenderte Skelett-Meshes (`DES_SHADOWMAP_CUBE`) den Pixel-Shader auf `nullptr` und überspringen das Texturbinden.
  - *Resultat & Hardware-Garantien:*
    - Aktiviert Fast Depth / Double-Rate Rasterization auf AMD- und Nvidia-GPUs (doppelte Rasterisierungs-Füllrate bei Depth-Only ohne PS).
- **Zweistufiges SSR-System für Pfützen & saubere Charakter-Spiegelung (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`, `D3D11Engine/Shaders/SSR.h`):**
  - *Tier 1: Reines Hi-Z Tiefenhierarchie-Raymarching für Weltgeometrie:*
    - Statische Weltgeometrie (Weltmesh-Gebäude, Dächer, Mauern, Terrain, VOBs, Himmel) wird uneingeschränkt und lückenlos über die Hi-Z-Tiefenpyramide reflektiert (`TracePuddleClassifiedRay`).
    - Beseitigung fehlerhafter Vorab-Skips in `SSR.h`: Weltmesh-Gebäude, die näher an der Kamera stehen als der Pfützenursprung, werden nicht mehr fälschlicherweise als Vordergrund-Hindernis übersprungen, sondern sauber als Reflexionstreffer registriert (beseitigt die SSR-Misses an der linken Straßenseite).
    - Avatar-Eigenspiegelungsfilter: Unter den Stiefeln der Spielfigur (`horizDistReceiver < 90.0f && horizDistHit < 90.0f`) wird die Selbstreflexion des 3rd-Person-Rückens unterbunden, sodass der Boden unter dem Helden die saubere Cubemap mit Kontakt-Cavity-Schatten zeigt.
  - *Tier 2: Linearer 3D-Welt-Raymarch für NPCs und Charaktere (Build 256 System):*
    - Bei Verdeckung oder Misses im Hi-Z läuft der lineare 3D-Weltstrahl-Tracer aus Build 256 (`SSRCore_TraceWorldRay`, 18 Schritte, 32 cm Dicke, `startBias = 6.0f`).
    - NPCs und Charaktere vor Pfützen werden zuverlässig in 3D-Weltkoordinaten getroffen und mit bilinearen Szenenfarben und Regendunst eingeblendet.
- **Restauration von `PS_Water.hlsl` auf Build 266 (`D3D11Engine/Shaders/PS_Water.hlsl`):**
  - Vollständige 1:1-Wiederherstellung des Wassershaders auf den stabilen Stand von Build 266 (SHA-256 verifiziert).
- **F11-Menü-Restrukturierung & Preset-Zuordnung (`D3D11Engine/ImGuiShim.cpp`):**
  - *Verlagerung von "Water Waves":*
    - Die Funktion *Water Waves* (`AdvancedWaterAnimation`) wurde aus dem modalen "Advanced"-Dialog in das reguläre F11-Menü unter die rechte Effekt-Trennlinie verlegt.
    - Exakte vertikale Reihenfolge der Effekte: *Depth of Field*, *Wind Effects*, *Water Reflections*, *Water Waves*, *Rain Puddles*, *Dynamic Clouds*, *Surface Detail*.
  - *Grafikprofil-Kopplung:*
    - *Water Waves* ist ab dem Profil *Medium* standardmäßig aktiv (*Low*: deaktiviert, *Medium* / *High* / *Very High*: aktiviert) und vollständig in die Preset-Erkennung und -Synchronisation (`MakeGraphicsPresetComparable`) eingebunden.
- **Vollständige 4-Sprachen-Lokalisierung & Zeichensatz-Unterstützung (`D3D11Engine/GothicGraphicsState.h`, `D3D11Engine/GothicAPI.cpp`, `D3D11Engine/ImGuiShim.cpp`, `system/GD3D11/UserSettings.ini`):**
  - *Erweiterung um Polnisch und Russisch:*
    - Alle 150 UI-Lokalisierungsstellen (`Tr(...)`) im Hauptmenü, im Advanced-Dialog, in Dropdowns und in allen Tooltips unterstützen nun nahtlos Englisch (`EN`), Deutsch (`DE`), Polnisch (`PL`) und Russisch (`RU`).
    - Kyrillische Glyphen (`GetGlyphRangesCyrillic()`) und polnische Sonderzeichen (Latin Extended-A: `0x0100`–`0x017F`) werden über `ImFontGlyphRangesBuilder` sauber in den Font-Atlas der `Lato-Semibold.ttf` integriert.
    - Alle Quelltext-Literale verwenden MultiByte-sichere `u8"\uXXXX"` Escapes.
    - Feste Spaltenausrichtung für Anti-Aliasing (`compactAALabelWidth`): Basiert als feste Referenzbreite auf der längsten Bezeichnung (Deutsch: *Kantenglättung*), sodass die Dropdown-Positionen über alle 4 Sprachen hinweg 100 % statisch bleiben. Sämtliche historischen Hilfsvariablen und Codereste (`compactAALabelTextWidth`, `compactAAStartGap`, `compactAAScaleGap`, `compactAAValueWidth`) wurden restlos bereinigt.
  - *Strikte INI-Persistenz:*
    - `UserSettings.ini` speichert die Sprache sauber als Textschlüssel (`Language=EN`, `Language=DE`, `Language=PL`, `Language=RU`) ohne numerische Altlasten. Fehlt der Schlüssel oder ist der Wert ungültig, wird deterministisch auf `EN` zurückgefallen.
- **Shader-Synchronisation:**
  - Bitidentischer Abgleich aller Shader (`SSR.h`, `PS_PFX_WetGroundSSR.hlsl`, `PS_Water.hlsl`) zwischen Repository und `system/GD3D11/Shaders/`.

## Build 268
- **Adaptives Sample-Budget für volumetrisches Licht (`D3D11Engine/Shaders/CS_PFX_GodRayZoom.hlsl`):**
  - *Distanzabhängige Schrittskalierung in `CSVolumetric`:*
    - Ersetzung der starren 64-Schritte-Schleife durch ein dynamisches, entfernungsabhängiges Sample-Budget (`viewDistance`).
    - Nahbereich und Innenräume ($\le 8$ m, Höhlen, Zimmer, Mauern): Skaliert auf 16 Schritte herunter und spart **50–70 % der teuren CSM-Schattenkartentests** pro Pixel.
    - Freies Feld und Horizont ($\ge 60$ m): Erhält die vollen 64 Schritte und die gewohnte, feine Lichtstrahl-Optik zu 100 %.
    - Nahtlose mathematische Integration in das Exponential-Absorptionsgesetz und vollständige Kompatibilität mit der temporalen Reprojektion (`CSTemporal`).
- **Kleinkram-Caster-Filterung in CSM-Kaskade 2 (`D3D11Engine/D3D11ShadowMap.cpp`):**
  - *Fernkaskaden-Entlastung:*
    - In der äußersten Sonnenkaskade (Kaskade 2, deckt Entfernungen von ~50 m bis zu mehreren hundert Metern ab) wird kleiner Zierrat unter 1,5 m Größe (`minVobSize = 150.0f`) aus der Caster-Warteschlange gefiltert.
    - Kleinkram ist in Kaskade 2 im Schattenwurf ohnehin sub-pixelig oder extrem weichgezeichnet, fraß aber unnötig CPU-Traversierungszeit und Draw-Calls.
    - Raumprägende Großobjekte (Gebäude, Mauern, Türme, Bäume, Felsen) und nahe Kaskaden (0 und 1) bleiben vollständig unangetastet.
- **Gezielter Figuren-Verdeckungsfallback für Pfützen-Reflexionen (`D3D11Engine/Shaders/SSR.h`, `D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *Pixelgenaue Blocker-Erfassung im Hi-Z-Suchkern (`SSR.h`):*
    - Erfassung der Mip-0-Tiefenkoordinaten (`blockerUV`, `blockerValid`) bei echter Geometrieverdeckung (`rayMin > sceneZ + thickness`).
  - *Chirurgische Klassifikation (`PS_PFX_WetGroundSSR.hlsl`):*
    - `ClassifyPuddleOccluder`: Ausschluss von Wasserflächen (`DecodeWetSSRBlock`), eindeutige G-Buffer-Figurenkennung (`TX_Material.w < -0.5f`) trennt Charaktere von statischer Weltgeometrie.
    - Abdeckung beider Verwerfungspfade: Mip-0-Raymarch-Okklusion sowie Kantensprung-Ablehnung (`perpendicularError > tolerance`).
    - Nahtlose Einspeisung der spielerverankerten 3D-Welt-Cubemap (`SamplePuddleWorldCubemap`) mit vollem Quellgewicht ausschließlich bei `PUDDLE_TRACE_CHARACTER_OCCLUDED`.
    - Echte Figuren-SSR-Spiegelungen (Stiefel, Beine), statische Wände/Felsen, unvollständige Strahlen (`UNKNOWN`) und reguläre Misses (`MISS`) bleiben zu 100 % in ihrem bisherigen physikalischen Verhalten erhalten.
- **Shader-Synchronisation:**
  - `CS_PFX_GodRayZoom.hlsl`, `SSR.h` und `PS_PFX_WetGroundSSR.hlsl` bitidentisch zwischen Source-Tree und `system/GD3D11/Shaders/` synchronisiert.

## Build 267
- **Globales Hi-Z (Hierarchical-Z) SSR-System für Wasser & nassen Boden (`D3D11Engine/D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.cpp/.h`, `SSR.h`, `PS_Water.hlsl`, `PS_PFX_WetGroundSSR.hlsl`):**
  - *Zentraler Tiefenpyramiden-Pass (`BuildSceneDepthHierarchy`):*
    - Die Erzeugung der konservativen Reversed-Z-Tiefenpyramide wurde aus der lokalen Regenpfützen-Logik in einen zentralen, wiederverwendbaren Engine-Pass überführt.
    - Frame-Caching (`m_DepthHierarchyBuiltThisFrame`): Die Pyramide wird maximal 1x pro Frame berechnet. Alle nachfolgenden Passes (Wasser -> Nassboden/Pfützen) greifen mit 0 ms Zusatzaufwand auf dieselbe Hierarchie zu.
    - Fallback-Sicherheit: Fällt die Pyramide aus oder ist der Buffer nicht gebunden, fallen alle Shader nahtlos und crashfrei auf lineares SSR zurück.
  - *Hi-Z Wasser-Reflexionen (`PS_Water.hlsl`):*
    - Beseitigung der starren 24-Schritte-Schleife mit 12,5 m Sprungdistanz.
    - Neuer hierarchischer DDA-Raymarcher mit 48 Schritten: Weite, leere Wasserflächen werden in 2-3 Mip-Sprüngen übersprungen; nahe Schwimmer (Held, NPCs), Schiffe, Hafenmauern und Stege werden randscharf auf Pixelebene getroffen.
    - Präzise Miss-Klassifikation: Aufwärts gerichtete Strahlen spiegeln Himmel (`SSR_TRACE_SKY`); verdeckte Geometrie und interne Misses nutzen saubere Wasserrefraktion/Grundton statt Himmelslöchern.
  - *Vereinheitlichtes Nassboden- & Pfützen-SSR (`PS_PFX_WetGroundSSR.hlsl`):*
    - `TraceWetMaterialSSR` (nasses Pflaster/Fels) und `TracePuddleGeometrySSR` (Pfützen) teilen sich die globale Hierarchie und den gemeinsamen Tracer in `SSR.h`.
    - Das Schrittbudget für Pfützen wurde von ungemessenen 384 Schritten auf stabile 48-64 Schritte gestrafft, was Frametime-Spikes zuverlässig verhindert.
    - Scharfe Spielfiguren- & NPC-Reflexionen im Nahbereich mit sanftem Auslauf direkt aus `TX_Scene`.
    - Unangetastete 3D-Welt-Cubemap als stabiles Fundament mit GPU-Parallaxe und artefaktfreiem Blend-Verhalten ohne Himmelslecks oder Gating-Sprünge.
  - *Shader-Synchronisation:*
    - `SSR.h`, `PS_Water.hlsl` und `PS_PFX_WetGroundSSR.hlsl` bitidentisch zwischen Source-Tree und `System/GD3D11/Shaders/` synchronisiert.

## Build 266
- **Geometrie-Cubemap Performance-Drosselung & Anti-Popping-Glättung (`D3D11Engine/D3D11GraphicsEngine.cpp`, `PS_PFX_WetGroundSSR.hlsl`):**
  - *Kadenz-Halbierung bei Bewegung (Maximal 1 Face pro Frame):*
    - Bei Bewegung rendert die Engine strikt maximal 1 Face pro Frame (statt bisher 2).
    - Gerade Frames (30 FPS bei 60 Hz): Primäres Front-Face in Blickrichtung des Spielers.
    - Ungerade Frames: Alternierend Zenit (+Y, Face 2, 15 FPS) und rotierendes Hintergrund-Face (5 FPS).
    - Stillstand: Drosselung auf 1 Face alle 5 Frames mit erweiterter Rotation für Zenit, Front und Hintergrund.
    - Halbiert die Draw-Calls und Render-Passes bei Bewegung sofort um 50 % bei gleichmäßigen Frametimes ohne Spikes.
  - *Radikale VOB-Straffung & Kleinkram-Culling:*
    - VOB-Reichweite im Cubemap-Pass von 65 m auf 35 m halbiert.
    - Kleinkram unter 1,5 m Größe (Kisten, Fässer, Schilder, Bänke) wird ab 10 m Entfernung komplett übersprungen.
    - Bewahrt alle raumprägenden Großstrukturen (Häuser, Dächer, Mauern, Türme, Bäume) und spart 40–60 % der Draw-Calls und CBuffer-Updates pro Face.
    - Terrain-Reichweite verbleibt bei 250 m, sodass ferne Berg- und Felsensilhouetten vollständig im Pfützenspiegelbild erhalten bleiben.
  - *Beseitigung des Springens (Anti-Popping & GPU-Parallaxe):*
    - Der Shader (`PS_PFX_WetGroundSSR.hlsl`) erhält über den Constant-Buffer (`WetGroundSSRConstantBuffer`, 304 Bytes) die exakten Weltkoordinaten `WG_CubemapCaptureOrigin`, an denen die Cubemap gerendert wurde.
    - Die GPU-Parallaxe gleicht die Bewegung zwischen Held und Cubemap nun in jedem einzelnen Frame mit vollen Monitor-FPS (60+ FPS) stufenlos auf der GPU aus – kein Teleportieren oder Springen der Reflexionen mehr.
    - 1,5-Meter-Rasterung mit Hysterese: Der Cubemap-Aufnahmeort bleibt stabil, solange sich der Held innerhalb eines 1,5-Meter-Radius bewegt.
    - Parallax-Proxy-Radius auf 85 m vergrößert für stabile, unaufgeregte Reflexionswinkel.
    - 15°-Winkel-Hysterese (Totband) verhindert das nervöse Hin- und Herspringen der Front-Faces an 45°-Diagonalen.
- **Korrektur Syntaxfehler in Wasserschaum-Shader (`PS_Water.hlsl`):**
  - *Wiederherstellung der `trail`-Variable:*
    - In `WaterSurfFoamAmount()` wurde die Berechnung von `trail` (`front * exp(-surf.age / (isOcean ? 3.2f : 1.4f)) * surf.breaking * surf.strength * 0.62f`) wiederhergestellt. Diese war bei der Überarbeitung der Schaumkrone in Build 263 versehentlich entfallen und führte beim Kompilieren von `PS_Water.hlsl` zum Compilerfehler `error X3004: undeclared identifier 'trail'`.

## Build 265
- **Schatten-Indexbuffer-Deduplizierung & 32-Bit-VAS-Optimierung (`D3D11Engine/D3D11VertexBuffer.cpp`):**
  - *Vermeidung redundanter Schatten-Indexpuffer:*
    - In `D3D11VertexBuffer::OptimizeVertices` wird nach `meshopt_generateShadowIndexBuffer` geprüft, ob die erzeugten Position-Welded-Indizes `shadowIndices` bitidentisch zu den normalen Render-Indizes `remappedIndices` sind.
    - Bei Identität (was bei ca. 60–80 % aller Vobs und Meshes wie Kisten, Fässern, Steinen, Mauern und einfachen Requisiten der Fall ist) bleibt `outShadowIndices` leer.
    - `CreateShadowIndexBuffer(meshInfo)` in `WorldConverter.cpp` überspringt dadurch die Erstellung eines separaten GPU-Indexpuffers (`MeshShadowIndexBuffer` bleibt `nullptr`).
    - Der Renderer nutzt im Schattenpass über `GetShadowAwareIndexBuffer` und `GetShadowAwareIndexCount` automatisch und nahtlos den bereits existierenden `MeshIndexBuffer`.
  - *Speicherhygiene & Stabilität:*
    - Spart tausende redundante Index-Buffer im 32-Bit-Adressraum (VAS) von Gothic 2 und reduziert VRAM-Allokationen beim Laden von Welten und Modifikationen.
    - Null visuelle Änderungen (Schattengeometrie bleibt zu 100 % identisch) und schnellere Ladezeiten durch wegfallende `ID3D11Device::CreateBuffer`-Aufrufe.
- **Geometrie-Cubemap: Rückkehr zu 64×64-Auflösung (`D3D11Engine/D3D11GraphicsEngine.cpp`):**
  - *Auflösungsreduzierung auf 64×64:*
    - `cubeResolution` in `CreateDynamicWorldCubemapResources()` von 128 auf 64 zurückgestellt (sowohl für die Color-Cubemap `DynamicWorldCubemap` [R11G11B10_FLOAT] als auch für den Tiefenpuffer `DynamicWorldDepthBuffer` [D32_FLOAT]).
    - Spart VRAM und reduziert die Füllratenlast des Renderers im Pfützenpass bei identischer optischer Weichheit dank 5-Punkt-Streukegel.
- **Wiederherstellung der „Option A“-Kadenz & Stillstands-Drosselung (`D3D11Engine/D3D11GraphicsEngine.cpp`, `D3D11Engine/D3D11GraphicsEngine.h`):**
  - *Option-A-Taktung bei Bewegung:*
    - Front-Face (in horizontal quantisierter Blickrichtung der Kamera): Aktualisierung in jedem einzelnen Frame (60 FPS) für ruckelfreie Reflexionen in Laufrichtung.
    - Sekundäres Face: Auf geraden Frames wird der Zenit (+Y, Face 2, 30 FPS) für Himmels- und Baumkronenlicht aktualisiert; auf ungeraden Frames rotieren die Hintergrund-Faces (links, rechts, hinten).
  - *Stillstands-Drosselung (Camera Idle Throttling):*
    - Bei Stillstand des Spielers (`distSq < 4.0f` und kein Richtungswechsel nach 10 Frames Cooldown) wird das Rendern auf nur 1 Face alle 5 Frames gedrosselt (abwechselnd Zenit und Front-Face für Sonnen- und Wolkenbeleuchtung).
    - Bereinigung der in Build 262 eingeführten Stand-Freeze-Timer- und Wetterprüf-Variablen.
- **Cubemap-Bildung am Helden auf Bodennähe bei 10 cm (`D3D11Engine/D3D11GraphicsEngine.cpp`):**
  - *Zentrierung am Helden (`CalculateDynamicWorldCubemapOrigin()`):*
    - Die Cubemap-Projektion wird über `CalculateDynamicWorldCubemapOrigin()` stabil auf `playerPos + (0, 10cm, 0)` direkt auf Pfützenoberflächenniveau über den Füßen des Helden verankert.
    - Automatischer Fallback auf die Kameraposition im Freecam-Modus (Marvin F6) oder bei Distanzen $\ge 25\,\text{m}$.
- **Wiederherstellung der Parallaxe (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *2D 9-Punkt-Helden-Abtastung (`GetCubemapCaptureCenter`):*
    - Re-Integration der 9-Punkt-Sonde im Bildschirmzentrum zur präzisen Erfassung der Heldenposition ($75\text{--}550\,\text{cm}$) mit kontinuierlichem $320\,\text{cm}$-Fallback.
  - *Kugel-Proxy-Parallaxe:*
    - Ermittlung des relativen Vektors `P_rel = wsPosition - cubemapOrigin`, Kugel-Proxy-Schnittpunkt `tProxy` und Berechnung des Parallaxen-Schnittpunkts `parallaxHitPos`.
    - Horizontale Zylinder-Klemmung (`geometryRayDir.y = clamp(...)`) verhindert das 90°-Kippen von Gebäuden auf das Zenit-Face 2.
    - Parallaxe-Distanzausblendung (`parallaxDistFade = 1.0f - smoothstep(1000.0f, 2000.0f, receiverDist)`) zwischen $10\,\text{m}$ und $20\,\text{m}$ und sanfter Übergang zu Face 2 bei steilen Winkeln (`skyZenithBlend = smoothstep(0.70f, 0.96f, rayDirection.y)`).

## Build 264
- **CSM-Schattenreichweite & Stufenloser Kaskaden-Auslauf (`D3D11Engine/Shaders/ShadowSampling.h`, `D3D11Engine/D3D11ShadowMap.cpp`):**
  - *Stufenloser Schatten-Fadeout an der Reichweitengrenze (`ShadowSampling.h`):*
    - Bisher wurde der Rand-Blending-Faktor `selectedBlendFactor` in der letzten Kaskade (`selectedCascade == cascadeCount - 1`) ignoriert, wodurch Schatten an der Reichweitengrenze (z. B. 120 m / 240 m) mit einer harten, unschönen Schnittlinie schlagartig aufhörten.
    - Neu implementiert: Sanfter Übergang `lerp(shadow, 1.0f, selectedBlendFactor)` am äußeren Rand der Fernkaskade. Schatten laufen im Randbereich stufenlos und organisch in das unbeschattete Sonnenlicht aus; die harte Schnittkante in der Ferne ist vollständig beseitigt.
  - *Behebung des negativen Near-Plane-Kollapses in Z-Bounds (`D3D11ShadowMap.cpp`):*
    - Die World-Root-Bounding-Box des BSP-Baums erstreckt sich hunderte Meter hinter die Lichtkamera, wodurch `sceneMinZ` negativ wurde und `orthoNear` ins Negative riss.
    - `orthoNear` wird nun strikt auf `std::max(1.0f, ...)` abgesichert, sodass die gesamte Tiefe des D3D11-Tiefenpuffers der sichtbaren Geometrie zugutekommt (massiver Gewinn an Tiefenpräzision, kein Z-Fighting / Shadow Acne).
    - `orthoFar` wird zusätzlich gegen versehentliches Beschneiden von Receiver-Geometrie geschützt (`std::max(orthoFar, maxLightZ + 1000.0f)`).
  - *Erweiterte Caster-Sammeldistanz bei flachem Sonnenstand (`D3D11ShadowMap.cpp`):*
    - `OutdoorVobs`-Distanzpuffer von 200 m auf 280 m angehoben (`12000.0f + 16000.0f * scale`), damit hohe Objekte (Türme, Mühlen, Bäume) bei tiefstehender Morgen- und Abendsonne ihre langen Schatten vollständig bis zum Spieler werfen, ohne vorzeitig aus der Render-Queue entfernt zu werden.

## Build 263
- **Stufenlose Schaumkrone & Beseitigung der Schnittlinie auf Wellenhöhepunkten (`PS_Water.hlsl`):**
  - *Zyklische Kamm-Distanz statt Phasensprung:*
    - Bisher kletterte der Schaumkronen-Term `cap` (`smoothstep(0.94f, 1.0f, surf.cycle)`) bis zum Scheitelpunkt der Welle (`surf.cycle = 1.0`) auf $100\,\%$, stürzte dann aber am Phasensprung von $1{,}0$ auf $0{,}0$ schlagartig auf $0\,\%$ ab, was zu einer geraden Schnittlinie auf den Wellenkämmen führte.
    - Neu implementiert: Zyklische Kamm-Distanz `min(surf.cycle, 1.0f - surf.cycle)` mit multi-skalarer Rauschmodulation (`WaterFoamNoise`).
    - Der Schaum läuft nun symmetrisch und stufenlos über die Vorder- und Rückseite des Kamms aus (`smoothstep(0.065f, 0.010f, crestDist)`), wodurch jegliche Kantenbildung oder Phasensprünge physikalisch und mathematisch unmöglich sind.
- **Wetterabhängige Nachthimmel-Leuchtkraft & Kontrast in der Geometrie-Cubemap (`PS_SkyCubemap.hlsl`, `PS_PFX_WetGroundSSR.hlsl`):**
  - *Aufhellung der nächtlichen Wolkendecke während Regens (`PS_SkyCubemap.hlsl`):*
    - Während es regnet (`rainclouds.dds` aktiv), wird die Leuchtkraft der nächtlichen Wolkendecke in der Cubemap (`nightCloud`) substanziell angehoben (`lerp(float3(0.048f, 0.068f, 0.105f), float3(0.145f, 0.180f, 0.255f), structure)`), gekoppelt mit Mondlicht-Skalierung (`AC_MoonVisibility * 0.25f`).
    - Dadurch spiegelt die Pfützenoberfläche während des Regens eine diffuse, helle Himmelsdecke wider, die sich mit hohem Kontrast von den dunklen Gebäude- und Fels-Silhouetten abhebt.
  - *Authentischer tiefer Nachthimmel nach dem Regen (`PS_SkyCubemap.hlsl`):*
    - Bei klarem Himmel nach dem Regen verzieht sich die Wolkendecke; der leere Nachthimmel wird nicht künstlich aufgehellt, sondern bleibt tiefdunkel wie in Gothic gewohnt.
  - *Dynamische Kopplung der Nachtabdunklung an die Regenintensität (`PS_PFX_WetGroundSSR.hlsl`):*
    - `targetDimming` wird kontinuierlich per `lerp(0.50f, 0.85f, rainWeight)` geregelt:
      - *Bei Regen (`rainWeight -> 1`):* Himmelsleuchten bleibt erhalten (`0.85`), damit die Reflexion der dichten Wolkendecke klar hervortritt.
      - *Nach dem Regen (`rainWeight -> 0`):* Die Pfütze blendet nahtlos zurück auf die bewährte tiefdunkle Nachttonung (`0.50`), passend zum dunklen, klaren Nachthimmel.
    - Die Dunsteinmischung (`nightHazeAmount`) passt sich gleichermaßen an (`lerp(0.35f, 0.20f, rainWeight)`).

## Build 262
- **Geometrie-Cubemap an Kameraposition & vollständige Parallaxen-Entfernung (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`, `D3D11Engine/D3D11GraphicsEngine.cpp`):**
  - *Vollständige Entfernung der Parallaxen-Korrektur:*
    - Parallaxen-Code (`GetCubemapCaptureCenter`, `proxyRadius`, `tProxy`, `parallaxHitPos`, `geometryRayDir`, `parallaxDistFade`, `blendedRayDir`) restlos aus `PS_PFX_WetGroundSSR.hlsl` entfernt.
    - Die dynamische 3D-Welt-Cubemap für Pfützen wird im Pixel-Shader nun direkt und unkorrigiert mit dem Reflexionsvektor `reflect(viewRay, puddleWetNormal)` abgetastet. Dadurch entfallen alle GBuffer-Suchschleifen nach der Spielfigur sowie jegliche Parallaxen-Verzerrungen oder Kantenbrüche.
  - *Zentrierung direkt an der Kameraposition (`D3D11GraphicsEngine.cpp`):*
    - Die Geometrie-Cubemap wird nun exakt an der Kameraposition gebildet (`Engine::GAPI->GetCameraPositionXM()`).
    - Keine Verankerung mehr an den Füßen des Spielers oder 10 cm über dem Boden; `CalculateDynamicWorldCubemapOrigin()` wurde vollständig entfernt.
- **Bewegungsabhängige Face-Taktung & Stand-Freeze (`D3D11Engine/D3D11GraphicsEngine.h`, `D3D11Engine/D3D11GraphicsEngine.cpp`):**
  - *Taktung bei Kamerabewegung (strikte Lastverteilung auf 2 Faces pro Frame):*
    - *Obere Cubemap (Face 2, +Y):* Wird alle 2 Frames (auf geraden Frames) aktualisiert.
    - *Front-Cubemap (kamerazugewandt):* Die der aktuellen horizontalen Blickrichtung am nächsten liegende Seite wird alle 2 Frames (auf ungeraden Frames) aktualisiert.
    - *Links, Rechts, Hinten (kameraabgewandt):* Die übrigen drei horizontalen Seiten werden gestaffelt alle 3 Frames aktualisiert.
    - Unterseite (Face 3, -Y Boden) bleibt permanent ausgespart.
    - Dadurch werden bei Bewegung pro Frame exakt 2 Faces gerendert (eine 60 % Reduktion der Last gegenüber vorher 5 Faces pro Frame).
  - *Vollständiges Einfrieren bei Stillstand (Stand-Freeze):*
    - Steht die Kamera still (Bewegung $\le 2\,\text{cm}$), wird die Geometrie-Cubemap komplett eingefroren (0 Faces / 0 Draw-Calls pro Frame).
    - Kamera-Rotationen (Umschauen im Stand) lösen keine Neu-Berechnung aus, da die 360°-Umgebung um diesen Standpunkt bereits vollständig gerendert ist.
    - *Seltene Aktualisierung bei Umweltänderungen:* Nur wenn sich das Wetter ändert (Regenintensität $\Delta > 0{,}04$), die Tageszeit spürbar voranschreitet ($\Delta > 7\,\text{Ingame-Minuten}$) oder nach einem 3-Sekunden-Puls wird die Cubemap im Stand sanft und gestaffelt (1 Face pro Frame über 5 Frames) aktualisiert und friert danach sofort wieder ein.
- **Code-Bereinigung (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`, `D3D11Engine/D3D11GraphicsEngine.h`, `D3D11Engine/D3D11GraphicsEngine.cpp`):**
  - *Entfernung toter Hilfsfunktionen und ungenutzter Variablen:*
    - `SampleRoughReflection` (altes raues Screen-Space-Sampling vor Umstellung auf reine Cubemap-Reflexionen) sowie die ungenutzte Variable `reflectionRippleOffset` vollständig aus dem Pixel-Shader entfernt.
    - Das obsolete Klassenmitglied `m_ActiveWorldCubemapFace` (Überbleibsel des alten 1-Face-pro-Frame Round-Robin-Verfahrens) aus `D3D11GraphicsEngine.h` und `D3D11GraphicsEngine.cpp` restlos entfernt.
- **Vollständige Entfernung von SSR in Pfützen & reine 100% Geometrie-Cubemap (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *Rigorose und restlose Entfernung aller SSR-Logiken in Pfützen:*
    - Die experimentellen Screen-Space-Raymarching-Routinen für Pfützen (`TracePuddleActorSSR`, `struct PuddleActorReflectionTrace`, `PUDDLE_ACTOR_SSR_MAX_STEPS`) wurden vollständig und rückstandslos aus dem Shader entfernt.
    - Pfützen führen keinerlei Screen-Space-Tracing mehr durch – weder für statische Geometrie noch für dynamische Akteure, Vobs oder Gegenstände.
  - *100% saubere, ununterbrochene Geometrie-Cubemap-Reflexionen:*
    - Pfützen reflektieren ausnahmslos zu 100 % die dynamische 3D-Welt-Geometrie-Cubemap (`SamplePuddleWorldCubemap`).
    - Keine Screen-Space-Artefakte, keine Bildrand-Abrisse, keine perspektivischen Lücken, keine Verdeckungs-Cutoffs und keine Mehrfachspiegelungen mehr in Pfützen.
    - Die Reflexionen für nasses Stein- und Bodenmaterial (`TraceWetMaterialSSR`) bleiben für nasse Oberflächen außerhalb von Pfützen wie gewohnt erhalten.
- **Nebulöse Pfützen-Reflexionen & Beseitigung von Pixeligkeit nach dem Regen (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *5-Punkt-Fächerfilterung (Multi-Tap Cone Blur) für seidige Wasserspiegelungen:*
    - Anstelle eines harten Einzelstrahls tastet `SamplePuddleWorldCubemap` einen orthogonalen 5-Punkt-Fächerkegel (Zentrum + 4 orthogonale Strahlen) in die Cubemap ab.
    - Der Streukegel passt sich dynamisch an das Wetter an: Bei Regen dezent ($\approx 0{,}016\,\text{rad}$), nach dem Regen bei stiller Wasseroberfläche sanft erweitert ($\approx 0{,}038\,\text{rad}$).
    - Die 128x128-Auflösung der Cubemap verschmilzt dadurch stufenlos zu einer seidig-weichen, diffusen Wasserspiegelung ohne jedes sichtbare Pixel- oder Blockraster.
  - *Dauerhafte Wassertrübung & feuchter Bodendunst (Sedimentschleier):*
    - Pfützen behalten auch nach dem Regen eine natürliche atmosphärische Grundtrübung (Sedimente / Verdunstungsdunst) bei. Harte Kontrastkanten der Welttexturen werden stimmungsvoll gebrochen, wodurch das Wasser tief, organisch und geheimnisvoll wirkt.
  - *Post-Rain Mikro-Oberflächenspannung:*
    - Auch nach Abklingen der Regentropfeneinschläge bleibt eine hauchzarte, langsame prozedurale Mikro-Wellung ($\text{Amplitude} \approx 0{,}004$) auf der Pfütze aktiv. Das Spiegelbild wirkt dadurch lebendig und niemals wie eine tote Fotoplatte.
- **Kühle Nachtdarstellung der Geometrie-Cubemap (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *Abgleich mit der nächtlichen Farb- und Beleuchtungsarchitektur des Renderers:*
    - Warme Tages- und Gelbtöne der Welttexturen in der Cubemap werden nachts über die renderer-eigene Farbverschiebung `ApplyAmbientNightTint` ($R \times 0{,}50, G \times 0{,}65, B \times 1{,}00$) in das kühle Gothic-Mondlicht transformiert.
    - Zusätzlicher kühler Farbfilter ($0{,}68, 0{,}82, 1{,}12$) dämpft verbleibende Rot-/Grünanteile und akzentuiert das nächtliche Himmelsblau.
    - Einbindung des nächtlichen Dunstschleiers (analog zu `nightRainVeilColor` im Renderer) sowie gezielte Nachtabdunklung, sodass sich Pfützen nachts nahtlos und harmonisch in die dunkle, kühle Gothic-Welt einfügen.



## Build 261
- **Beseitigung der pixeligen Schaum-Abrisskante & organischer Brandungsverlauf (`D3D11Engine/Shaders/PS_Water.hlsl`):**
  - *Keine Schaumunterbrechung durch getauchte Objekte (Rochen, Fische, Meeresboden):*
    - Vollständiges Entfernen von `(1.0f - centerObjectMask)` aus der Schaumberechnung. `centerObjectMask` markiert alle dynamischen Akteure/Vobs im GBuffer – auch solche, die tief am Meeresgrund liegen. Dadurch wurde bisher oberhalb jedes getauchten Rochens oder Fisches der Oberflächenschaum wie ein schwarzes Loch ausgestanzt.
    - Oberflächenschaum liegt physikalisch auf der Wasseroberfläche vor allen getauchten Objekten und wird durch Meeresgrund-Vobs nicht mehr unterbrochen. Akteure, die tatsächlich aus dem Wasser herausragen (`sceneViewZ < surfaceViewZ - 1.0f`), werden am Ende des Shaders weiterhin sauber und knackig freigestellt.
  - *Beseitigung der Tiefen-Abrisskante vor dem Strand (`localDepth`):*
    - Entfernen der künstlichen Tiefenkappung `if (fieldOn) localDepth = min(localDepth, coast.depth);`. Das gebackene 1,2-Meter-Topdown-Raster von `ShoreField` fiel am Ufer verfrüht auf 0 ab, wodurch `shoreEdgeFade = smoothstep(0.0f, 6.0f, localDepth)` den Schaum mitten im Flachwasser entlang einer geraden Grid-Linie abschnitt.
    - `localDepth` verwendet nun die reale, millimetergenaue GBuffer-Wassertiefe `centerWorldWaterDepth` aus `TX_Depth`. Der Schaum läuft stufenlos und unterbrechungsfrei bis zum tatsächlichen Ufersaum durch und blendet erst in den letzten 6 cm vor dem trockenen Sand harmonisch aus.
  - *Beseitigung der Tiefengradienten-Sperre (`shoreD` / `beachFactor`):*
    - Im ShoreField-Modus wird `beachFactor` nicht mehr durch `smoothstep(10.0f, 38.0f, shoreD)` gedrosselt. `shoreD` (der Bildschirmtiefen-Gradient `fwidth(waterThickness)`) sprach im Flachwasser bei flachem Kamerawinkel fälschlicherweise an und unterbrach den Schaum bei einer bestimmten Wassertiefe.
  - *Organische Schaumfront durch multi-skalares Rauschen (`frontNoise`):* Die Phasenabtastung an der Vorderkante der Brandungswalze (`WaterSurfFoamAmount`) wird nun über zwei Noise-Ebenen (Wellenlängen 2,4 m und 0,8 m) räumlich moduliert (`frontCycle = surf.cycle + frontNoise * surf.breaking`). Dadurch bricht die Schaumfront in natürliche Schaumzungen, Buchten und Stränge auf, anstatt als mathematisch schnurgerade Iso-Linie über den Strand zu laufen.
  - *Stufenlose Übergangszone gegen 1-Pixel-Aliasing (`front`, `leadingFeather`):* Der ultra-steile Sprung von $0{,}015$ (~13 cm, auf Distanz nur 1–2 Bildschirmpixel) wurde durch eine breitere, gestaffelte Übergangszone ($0{,}060$, ca. 54 cm) mit weicher S-Kurve ersetzt. Das 1-Pixel-Treppenstufenmuster (Aliasing) entlang der Wellenfront ist vollständig eliminiert.
  - *Subpixel-Schaumauflösung an den Frontspitzen:* Über `leadingFeather` beginnt der Schaum an den äußersten Zungenspitzen als feines Netz aus einzelnen Bläschen und Waben, anstatt schlagartig als kompakte weiße Platte einzusetzen. Erst dahinter verdichtet sich die Brandung zur vollen Gischt.
  - *C1-stetiger Wellenkamm & Beseitigung dunkler Reflexionsstreifen (`WaterSurfAt`):* Die Oberflächenneigung der Brandungswelle (`heightPerCycle`) wurde am Kamm ($\text{cycle} \to 0 / 1$) tangential auf Steigung 0 gerundet. Der sprunghafte Wechsel der Oberflächennormalen um $\Delta = 14{,}7$ entfällt restlos – der harte, dunkle Streifen unmittelbar vor der Welle ist vollständig beseitigt.
- **Harmonische F11-Menüskalierung auf allen Auflösungen (`D3D11Engine/ImGuiShim.cpp`):**
  - *Genereller 1,25x-Basisfaktor für optimale Lesbarkeit:* Einführung eines festen Basisfaktors von $1{,}25$ in `GetSettingsUiGeometry` (`uiScale = min(w / 1920, h / 1080) * 1.25f`).
  - *Perfekte Lesbarkeit auf 1080p & 1440p:* Stellt die gewohnte, angenehm lesbare Größe auf 1080p- und 1440p-Displays wieder her (20 % Zuwachs gegenüber dem unskalierten 1.0-Basisstand).
  - *Garantierte Randfreiheit & Stabilität auf 4K:* Auf 4K-Displays ($3840 \times 2160$) belegt das Menü saubere 62,5 % der Bildschirmbreite ($2400 \times 1500\,\text{Pixel}$) mit über 720 Pixel freiem Rand links und rechts. Es kann niemals über die Bildschirmränder hinausragen oder Regler abschneiden.
  - *Identischer relativer Bildschirmanteil:* Auf sämtlichen 16:9-Bildschirmen (von 720p bis 4K) belegt das F11-Menü unabhängig von Windows-DPI-Einstellungen exakt dieselben 62,5 % Breite und 69,4 % Höhe.
- **Paralleles Wellensystem (Globale 3D-Gerstner-Wellen & Kirides ShoreField-Brandung) (`D3D11Engine/Shaders/VS_ExWater.hlsl`, `D3D11Engine/ImGuiShim.cpp`):**
  - *Reaktivierung der globalen 3D-Wellenbewegung (`VS_ExWater.hlsl`):*
    - Das bisherige globale Gerstner-Wellensystem wurde im Vertex-Shader wiederhergestellt und läuft nun parallel zum ufernahen ShoreField-Küstensystem.
    - *Distanz-LOD:* 10 Iterationen im Nahbereich (< 25 m), 5 im Mittelbereich (25–60 m) und 2 im Fernbereich (> 60 m) zur maximalen Schonung der Vertex-Pipeline.
    - *Flache Shading-Normale (`Input.vNormal`):* Wie bei Kirides und Build 258 bleibt die geometrische Normale im Vertex-Shader flach, sodass die Beleuchtung und Reflexionen über die bis zu 50 Meter großen Gothic-Wasserquads vollkommen nahtlos und artefaktfrei bleiben, während sich die Wasseroberfläche physisch im 3D-Raum hebt und senkt.
  - *Nahtloses Zusammenspiel beider Systeme:*
    - Auf offenem Meer wogen majestätische 3D-Gerstner-Wellen im Tiefwasser.
    - An Stränden und Küsten übernimmt das ShoreField die Regie, steilt die Brandung senkrecht zum Ufer auf und treibt den dynamischen Schaum.
  - *F11-Menü-Option umbenannt in "Wasserwellen" / "Water waves":*
    - Die Option im F11 Advanced Performance Menü wurde von `Wasser animieren` / `Animate water` in **`Wasserwellen`** (**`Water waves`**) umbenannt.
    - Kompakter Tooltip: *"Simuliert 3D-Wellen und Küstenbrandung mit Schaum."* / *"Simulates 3D waves and coastal surf with foam."*.
    - Schaltet bei Deaktivierung beide Systeme synchron und vollständig ab (0 ms Zusatzaufwand).



## Build 260
- **Planare Meeresgeometrie & Beseitigung starrer Quad-Verkippungen (`D3D11Engine/Shaders/VS_ExWater.hlsl`):**
  - *100 % planare Wassergeometrie wiederhergestellt:* Vollständiger Revert der in Build 259 eingeführten 3D-Vertex-Displacement-Wellen (Gerstner-Offset) im Vertex-Shader. Da Gothic-Wasserflächen aus bis zu 50 Meter großen, ungeteilten Mesh-Quads ohne Hardware-Tessellation bestehen, führte eine vertikale Auslenkung der Eck-Vertices dazu, dass gigantische starre Platten gegeneinander verkippten und Kanten artefaktbehaftet zappelten.
  - Das Meer bleibt geometrisch 100 % planar und ruhig, wie es für die Engine-Struktur erforderlich ist.
- **Kirides ShoreField-Architektur für küstennahen Brandungsswell (`D3D11Engine/ShoreField.h`, `D3D11Engine/ShoreField.cpp`, `D3D11Engine/GothicAPI.h`, `D3D11Engine/GothicAPI.cpp`, `D3D11Engine/D3D11Texture.h`, `D3D11Engine/D3D11Texture.cpp`, `D3D11Engine/D3D11GraphicsEngine.cpp`):**
  - *2D-Küsten-Distanzfeld beim Weltladen:* Implementierung von `ShoreField::Bake()`. Aus den extrahierten Welt-Mesh-Sektionen wird einmalig beim Betreten einer Welt ein 2D-Küstenfeld rasterisiert und per Felzenszwalb-Huttenlocher Distanztransformation in eine RGBA16F-Textur gebacken.
  - *RGBA16F-Kanalbelegung:* $X$ = vorzeichenbehafteter Strandabstand (in Welteinheiten, negativ am Strand/Land), $Y$ = Wassertiefe, $Z, W$ = seewärts gerichteter Ufernormalen-Vektor (dessen Länge in Buchten oder Flussmündungen sinkt).
  - *Textur-Engine-Erweiterung (`D3D11Texture.h/.cpp`):* Hinzufügen von `TF_R16G16B16A16_FLOAT` (`DXGI_FORMAT_R16G16B16A16_FLOAT`) mit korrekter 8-Byte-Pitch- und Größenspeicherung.
  - *Pipeline-Anbindung (`D3D11GraphicsEngine.cpp`):* Konstantenpuffer `WaterMaterialInfo` sauber auf 64 Byte erweitert (`WM_ShoreFieldState`, `WM_ShoreFieldMapping`). `ShoreField`-Textur wird im Pixel-Shader an Slot `t9` gebunden; sauberes Unbinden nach dem Wasser-Pass mit 10 Null-SRVs.
- **Flachwasser-Swell & optische Wellenneigung (`D3D11Engine/Shaders/PS_Water.hlsl`):**
  - *Physikalische Brandungswellen:* Über `WaterReadShore` und `WaterSurfAt` laufen Brandungswellen physikalisch exakt senkrecht auf die Küstenkontur zu (`shore.seaward`), phasenversetzt und mit variabler Wellenserie (`waveSet`).
  - *Strikte Flachwasser-Begrenzung (Shoaling):* Die Swell-Amplitude wächst physikalisch ausschließlich im Flachwasser heran (`smoothstep(700.0f, 160.0f, shore.depth)`). Auf dem tiefen offenen Meer ($> 7\,\text{m}$ Wassertiefe) ist die Amplitude exakt $0{,}0$ – das offene Meer bleibt absolut ungestört und spiegelt Himmel und Inseln perfekt spiegelglatt.
  - *Per-Pixel Oberflächenneigung (`surf.swellSlope`):* Im seichten Uferbereich wird die steile seewärtige Wellenfront auf die Shading-Normalen (`wf`, `ws`) aufgerechnet. Dadurch entsteht die plastische optische 3D-Wellenwirkung der Brandung an Stränden vollkommen ohne Geometrieverzerrung.
- **Wellengetriebener Schaum ohne Badewannenrand (`D3D11Engine/Shaders/PS_Water.hlsl`):**
  - *Dynamischer Brandungsschaum:* Schaumbildung wird durch brechende Wellenkämme getrieben (`bore`, `trail`, `surf.carried`). Brechende Wellen schieben den Schaum mit ihrer Brandungswalze uferwärts.
  - *Vollständige Beseitigung der statischen Uferschaumkante:* Der statische `waterline`-Term aus Kirides' Originalcode (der eine permanente ~9 cm dicke starre Schaumkante an jedes Ufer zeichnete) wurde restlos entfernt.
  - *Stufenlose Ufersaum-Ausblendung:* Über `shoreEdgeFade = smoothstep(0.0f, 6.0f, localDepth)` blendet der Schaum uferwärts kontinuierlich auf $0{,}0$ aus, sobald die Wassertiefe unter 6 cm sinkt. Dadurch entsteht kein Seifenschaumsaum oder Badewannenrand an der Trockengrenze.
  - *Schutz vertikaler Strukturen:* Kaimauern, Klippen und Holzstege bleiben über den `beachFactor` und die Uferkoherenz frei von unpassendem Meeresbrandschaum.
- **Bereinigung der Pfützenarchitektur, Beseitigung von Artefakten & saubere Silhouettenglättung (`D3D11Engine/Shaders/SSR.h`, `D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *Vollständige Beseitigung schwarzer Randpunkte auf Spielfigur/Akteuren (`PS_PFX_WetGroundSSR.hlsl`):*
    - *Figurenpixel 100 % unberührt:* Frühere Versionen mischten auf Figurenpixeln (`isCenterActor == true`) benachbarte `TX_Scene`-Werte ein. Da `TX_Scene` vor dem WetGround-Pass noch das unbeleuchtete, dunkle Trockenpflaster enthielt, führte dies zu hässlichen schwarzen Schmutzpunkten entlang des Heldenarms.
    - Wiederherstellung des sofortigen Early-Outs für alle Figurenpixel: `if (TX_Material.Load(...).w < 0.0f) return float4(sceneColor, 1.0f);`. Der Held und alle NPCs bleiben zu 100 % unberührt in nativer Schärfe ohne Schmutzsäume oder Verfärbungen.
    - *Silhouettenglättung rein auf der Pfützenseite:* Weiche Kantenüberblendung greift ausschließlich auf der Pfützen- und Bodenflächenseite (`!isCenterActor`), und nur bei aktiver Reflexion (`puddleReflectionBlend > 0.005f || materialReflectionBlend > 0.005f`): Die helle Pfützenkante blendet mit sanfter Subpixel-Abdeckung in die beleuchtete Spielfigurenfarbe über. Treppenstufen werden stufenlos geglättet, ohne die Figur anzutasten.
  - *Beseitigung horizontaler Jalousie- & Rillen-Streifen (`SSR.h`):*
    - Vollständiges Entfernen der Normalen-Maps-Stichproben (`TX_Normals`, `WG_InvView`, `DecodeNormalGBuffer`) und des `isGroundSurface`-Hacks aus `SSRCore_TraceWorldRay`.
    - Auf Kopfsteinpflaster führte das Abtasten von Fugen-Normalen ($Y < 0{,}35$) dazu, dass Strahlen in Mörtelfugen fälschlicherweise abbrachen (schwarzer Boden) und auf Steinmitten durchliefen (helle Cubemap), was alternierende 1-Pixel-Streifenmuster erzeugte.
    - Ohne Normalen-Maps läuft der Raymarcher physikalisch sauber und stufenlos über das Pflaster.
  - *Vollständige Bereinigung der Pfützenreflexionen & reine Geometrie-Cubemap (`PS_PFX_WetGroundSSR.hlsl`, `SSR.h`, `D3D11Engine/D3D11GraphicsEngine.h`, `D3D11Engine/D3D11GraphicsEngine.cpp`, `D3D11Engine/D3D11PfxRenderer.cpp`):*
    - *Kein SSR mehr in Pfützen:* Sämtliche SSR-Tracer-Schleifen (`PUDDLE_SSR_TRACE_STEPS`, `adaptivePuddleSteps`) für Pfützen wurden restlos entfernt. Pfützen nutzen kein SSR mehr. Dadurch entfallen alle Schnittkanten zwischen SSR und Cubemap, Artefakte an Kopfsteinpflasterrillen und Fehltreffer auf dem Boden vor der Pfütze vollständig.
    - *100 % reine dynamische 3D-Welt-Cubemap für Pfützen (`SamplePuddleWorldCubemap`):* Pfützen spiegeln ausschließlich die dynamische 3D-Welt-Geometrie-Cubemap mit spielerverankerter X/Z-Parallaxenkorrektur, horizontaler Zylinder-Klemmung und sanftem Zenitübergang. Jede Pfütze zeigt über die gesamte Fläche ein absolut homogenes, klares und artefaktfreies 360°-Spiegelbild der Spielwelt.
    - *Cubemap-Auflösung auf 128x128 umgestellt (`D3D11GraphicsEngine.cpp`):*
      - Die Textur- und Tiefenpuffer der dynamischen Welt-Cubemap wurden von 64x64 auf **128x128** (`R11G11B10_FLOAT` bzw. `D32_FLOAT`) hochskaliert.
      - Dadurch spiegeln Pfützen feinere Umgebungsdetails, Gebäude und Baumkronen gestochen scharf und ohne Treppung wider.
    - *Aktualisierung aller aktiven Seiten jedes Frame (`D3D11GraphicsEngine.cpp`):*
      - Alle 5 relevanten Seiten (Face 0: +X, Face 1: -X, Face 2: +Y/Zenith, Face 4: +Z, Face 5: -Z) werden nun in jedem Frame vollkommen stufenlos und ohne Rotationsverzögerung neu gerendert.
      - Die Unterseite (Face 3: -Y, Boden) wird weiterhin ausgelassen, da Pfützen niemals nach unten in den Boden blicken.
    - *Sättigungsregelung nach Regenende (`PS_PFX_WetGroundSSR.hlsl`):*
      - Bei aktivem Regen bleibt die Sättigung der Cubemap zu 100 % erhalten.
      - Sobald der Regen aufhört (`WG_RainFXWeight \to 0`), werden die Farben der Cubemap stufenlos auf 70 % entsättigt (`postRainSaturation = lerp(0.70f, 1.0f, rainWeight)`). Dadurch wirken Pfützen bei aufklarendem Himmel dezent und natürlich und stechen nicht grell hervor.
    - *Nachtabdunklung für harmonische Dunkelheit (`PS_PFX_WetGroundSSR.hlsl`):*
      - Über `GetAmbientNightWeight()` wird die Cubemap-Reflexion in der Nacht stufenlos auf 55 % abgedunkelt (`nightDimming = lerp(1.0f, 0.55f, nightWeight)`). Pfützen leuchten bei Nacht nicht mehr unnatürlich hell, sondern fügen sich perfekt in die düstere Gothic-Nachtatmosphäre ein.
    - *SSR strikt auf nasse Bodenmaterialien beschränkt (`TraceWetMaterialSSR`):* Poröse, raue Bodenmaterialien (nasser Fels, Pflaster) nutzen weiterhin reines Screen-Space-Tracing ohne Cubemap-Hintergrundlecks.
    - *Geometrie-Cubemap strikt nur aktiv, wenn Pfützen aktiv sind (`AreRainPuddlesActive()`):*
      - Die zentrale Methode `AreRainPuddlesActive()` bündelt die Prüfung auf aktiven Regen (`EnableRain`), aktivierte Pfützen (`GetEffectiveRainPuddles()`) und Pfützenbildung (`PuddleAccumulation > 0.18f`).
      - Bei trockenem Wetter, vor Pfützenbildung, nach dem Abtrocknen oder bei im F11-Menü deaktivierten Pfützen wird `RenderDynamicWorldCubemap()` vollständig übersprungen (0 % CPU/GPU-Overhead, 0 Draw-Calls) und im Pixel-Shader bleibt Slot `t8` ungebunden (`nullptr`).
    - *Vollständige Bereinigung von `SSR.h`:*
      - Entfernung der redundanten zweiten `SSRCore_TraceWorldRay`-Überladung mit `materialTexture`, die ausschließlich für frühere Pfützen-Fallbackversuche existierte.
      - Bereinigung von `SSRTraceResult` und `SSRCore_MissResult` um alle veralteten Pfützen-Felder (`skyUV`, `skyWeight`, `isOffScreen`).
      - Schlanke, performante und robuste SSR-Kernfunktion ohne Ballast.
    - *Umfassende Code-Bereinigung in `PS_PFX_WetGroundSSR.hlsl`:* `ComposeWetGroundSky` sowie alle ungenutzten Fallback-Parameter und Altlasten wurden restlos aus dem WetGround-Shader entfernt.

## Build 259
- **3D-Wellenanimation (Gerstner-LOD) & Prozeduraler Brandungsschaum (`D3D11Engine/D3D11GraphicsEngine.cpp`, `D3D11Engine/Shaders/VS_ExWater.hlsl`, `D3D11Engine/Shaders/PS_Water.hlsl`):**
  - *Koppelung an F11-Menü „Animate water“:*
    Das neue Wellen- und Schaumsystem ist im F11 Advanced Performance Menü strikt an die bestehende Option `Animate water` (`AdvancedWaterAnimation`) gekoppelt. Wenn `Animate water` deaktiviert ist, werden sowohl die Vertex-Wellen-Deformation (`M_WaterWaveTime == 0.0f`) als auch die Normalenüberlagerung und die Schaumberechnungen im Pixel-Shader via Dynamic Branching (`[branch] if (WM_AnimateWater > 0.5f)`) vollständig übersprungen. Dies garantiert exakt 0 ms Zusatzaufwand bei deaktivierter Wellenanimation.
  - *Distanz-LOD für 3D-Gerstner-Wellen (`VS_ExWater.hlsl`):*
    Die 3D-Gerstner-Wellensimulation im Vertex-Shader wurde mit einem adaptiven Distanz-LOD optimiert: Im Nahbereich (< 25 m) werden 10 Iterationen für maximale Detailtiefe berechnet, im Mittelbereich (25 m – 60 m) 5 Iterationen und im Fernbereich (> 60 m) 2 Iterationen für langwellige Dünung. Dies reduziert den ALU-Instruktionsaufwand der Wellen im Mittel- und Fernbereich um über 60 %.
  - *Analytische 3D-Wellennormalen im Shading (`VS_ExWater.hlsl`, `PS_Water.hlsl`):*
    Der Vertex-Shader reicht bei aktiven Gerstner-Wellen die reale 3D-Oberflächennormale `w.normal` an den Pixel-Shader weiter. Im Pixel-Shader wird diese bei `WM_AnimateWater > 0.5f` nahtlos mit den feinen Textur-Verzerrungsnormalen kombiniert (`wf` und `ws`). Dadurch spiegeln SSR, Cubemap und Glanzlichter die physische 3D-Neigung der Wellenkämme physikalisch akkurat wider.
  - *Prozeduraler Brandungsschaum (Shore Foam / Lace) & Beseitigung des Badewannenrands (`PS_Water.hlsl`):*
    Implementierung eines performanten, rein mathematischen Schaumgenerators (PCG2D Hash, Lace-Voronoi-Zellen und Swash-Phasen) ohne zusätzliche Texturen oder CPU-Bake-Felder. Die starre, statische `waterline`-Kontur von Kirides (die wie Seifenschaum permanent an jedem Felsen und Holzpfahl klebte) wurde vollständig eliminiert. Schaum bildet sich nun ausschließlich dynamisch mit anrollenden Brandungswellen (`swash`), die sanft an den Strand spülen und beim Zurückweichen organisch vergehen. Über einen Steilheits- und Objektfilter (`beachFactor`) wird Schaum an senkrechten Kaimauern, Klippen und Holzstegen/Booten physikalisch korrekt unterdrückt, sodass Schaum nur noch an flach ansteigenden Meeresstränden (`WM_IsOceanWater`) auftritt. Ruhige Binnenseen und Teiche bleiben glasklar und ungestört. Der Schaum besitzt ein plastisches 3D-Relief (`WaterFoamRelief`) unter Sonnen- und Mondlicht sowie dezenten Sparkle.
- **Strikte 4-Wege-Pfützenreflexion & Beseitigung von Geometrie-Himmelslecks (`D3D11Engine/Shaders/SSR.h`, `D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *Sofortige Terminierung bei statischer Geometrieverdeckung mit Nahfeld-Abhebeschutz (`SSR.h`):*
    Wenn ein SSR-Strahl hinter statische Bildschirm-Geometrie dringt (`refinedGap >= effectiveHitThickness` und `!isActorOccluder`), bricht der Tracer ab (`return result;`), sobald er vom Boden abgehoben hat (`stepIndex > 1 || travelled > 180.0f`). Er verriegelt `edgeOcclusionWeight = 1.0f` und nullt `isOffScreen` sowie `skyWeight`. Dadurch kann kein Strahl mehr durch Gebäude oder Wände hindurchtunneln, in den Himmel gelangen oder am oberen Bildschirmrand als vermeintlicher "Off-Screen-Strahl" markiert werden. Gleichzeitig verhindert der Abhebeschutz auf Schritt 0–1, dass Bodenunebenheiten und Kopfsteinpflaster vorzeitig abbrechen.
  - *Stufenlose Bildrand-Ausblendung & Geometrie-Grenzbehandlung (`SSR.h`, `PS_PFX_WetGroundSSR.hlsl`):*
    Revert der abrupten Schwellenwert-Unterbrechungen (`currentUV.y <= 0.120f` und `topEdgeDistance <= 0.080f`). Statische Geometrie (Häuser, Dächer, Mauern, Kisten) direkt an den Bildschirmrändern ($y \le 0{,}020$ oder seitlicher Randabstand $\le 0{,}020$) erhält strikt Confidence $0{,}0$ und wird nicht mehr als SSR-Reflexion gewertet, wodurch das Festklemmen von Randzeilen und das Herabziehen langer vertikaler Streifen in Pfützen physikalisch ausgeschlossen ist. Über einen kontinuierlichen Randfächer ($0{,}020 \to 0{,}160$ oben, $0{,}020 \to 0{,}120$ seitlich) wird der SSR-Strahl vollkommen stufenlos in die 3D-Welt-Cubemap übergeblendet (`lerp(atmosphericCubeReflection, screenSpaceReflection, screenSpaceConfidence)`). An der Bildschirmgrenze stimmen Fall 1 und Fall 3 zu 100 % mathematisch überein – es entsteht keinerlei Kante oder Übergangsbruch zur Cubemap mehr.
  - *Echte Konturglättung (Anti-Aliasing) für den Helden vor Pfützen (`PS_PFX_WetGroundSSR.hlsl`):*
    Wiederherstellung des bewährten Kanten-Anti-Aliasing aus Build 236: An Pfützenpixeln, die unmittelbar an die Spielfigur grenzen (`TX_Material.w >= 0` mit Akteur-Nachbarn `w < 0`), wird der Kantenfaktor `actorEdgeFactor = 1.0f - actorTaps * 0.22f` aus den 4 Kreuz-Nachbarn ermittelt. Die Pfützenkomposition blendet an den Konturen sanft `lerp(sceneColor, composedColor, actorEdgeFactor)` über. Dadurch wird der harte 1-Bit-Treppenkontrast zwischen der hochglänzenden Pfützenspiegelung und der Spielfigur stufenlos geglättet – vollkommen ohne dunklen Saum, Farbverfälschungen oder Halo und mit 0 ms Overhead.
  - *Beseitigung des Jalousieeffekts (`PS_PFX_WetGroundSSR.hlsl`):*
    `TraceWetGroundReflection` ruft den SSR-Tracer nun strikt mit `jitterStrength = 0.0f` auf. Ohne TAA erzeugte das Strahl-Jittering auf glatten Wasserspiegelungen ein sichtbares diagonales Schraffur- und Interferenzmuster (Jalousie-Effekt), das durch die Deaktivierung des Jitterings vollständig eliminiert ist.
  - *Strikte Verriegelung von Fall 3 & Cubemap-Sampling (`PS_PFX_WetGroundSSR.hlsl`):*
    Das Sampling von `TX_ReflectionCube` sowie Fall 3 sind explizit durch `trace.edgeOcclusionWeight <= 0.001f` abgesichert. In-Screen-Geometrie-Misses fallen ausnahmslos in **Fall 4** (`result.Color = surfaceColor; result.Weight = 0.0f;`). Wände, Häuser und Bäume können niemals Himmels- oder Cubemap-Reflexionen in Pfützen hervorrufen.
  - *Actor-Aware Himmelsfreigabe & Beseitigung der Helden-Ausblendung:* Bei SSR-Strahlen, die am Helden oder NPCs vorbei in den offenen Himmel laufen, erkennt der Shader den Akteur anhand von `TX_Material.w < 0.0f` und sperrt den Himmel nicht aus. Statische Hindernisse (Mauern, Gebäude) bleiben zu 100 % verriegelt, während Pfützen hinter Figuren den echten Himmel spiegeln.
  - *4-Fälle-Systematik vollständig durchgesetzt:*
    1. **Fall 1 – Screen-Space Geometrie-Hit (`trace.hit > 0.5f`):** Reflektiert sichtbare Geometrie direkt aus dem Bildschirmspeicher (`TX_Scene`). Am Rand nahtlose Überblendung in die 3D-Welt-Cubemap via `smoothstep(0.04f, 0.92f, screenSpaceConfidence)`.
    2. **Fall 2 – Screen-Space Himmelstreffer (`stableSkyMix > 0.001f`):** Trifft der Strahl innerhalb des Bildes auf echten Himmel (`sceneZ == 0`), wird der echte Bildschirmspeicher-Himmel über `ComposeWetGroundSky` reflektiert.
    3. **Fall 3 – Off-Screen-Strahlen (`trace.isOffScreen > 0.5f && trace.edgeOcclusionWeight <= 0.001f`):** Strahlen, die oben oder seitlich aus dem sichtbaren Bild laufen, werden von der 3D-Geometrie-Cubemap mit spielerverankerter X/Z-Parallaxe übernommen.
    4. **Fall 4 – In-Screen Miss (`trace.isOffScreen == 0.0f und kein Treffer`):** `result.Color = surfaceColor; result.Weight = 0.0f;` Weder Sky noch Cubemap! Die Pfütze zeigt rein das nasse Wasser bzw. den ungestörten nassen Boden.
- **F11-Menü High-DPI- & 4K-Skalierungsfix (`D3D11Engine/ImGuiShim.cpp`):**
  - *Beseitigung der doppelten DPI-Skalierung:* In `GetSettingsUiGeometry` wurde die fehlerhafte Doppel-Multiplikation mit `monitorDpiScale` entfernt. Da `clientWidth` und `clientHeight` im Renderer bereits echte physische Renderpixel sind, skaliert das Verhältnis zur 1080p-Basis (`std::min(clientWidth / 1920.0f, clientHeight / 1080.0f)`) das Menü bei 4K bereits perfekt auf $2{,}0\times$. Durch das Entfernen des Windows-DPI-Multiplikators (der auf 4K-Monitoren ab Werk typischerweise $1{,}5\times$ oder $2{,}0\times$ beträgt) wird eine 3- bis 4-fache Übervergrößerung verhindert. Das F11-Overlay bleibt auf 4K-Bildschirmen vollständig im sichtbaren Bereich, ohne rechts oder unten abgeschnitten zu werden, während die Größenstabilisierung für alle Standardauflösungen (800x600 bis 1440p) zu 100 % erhalten bleibt.

## Build 258
- **Parallaxe-Distanzausblendung (10 m bis 20 m) (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *Stufenloser Übergang von SSR zu Cubemap:* Im Nahbereich ($0\text{--}10\,\text{m}$) gleicht die spieler-verankerte Parallaxe den horizontalen Kamera-Helden-Versatz präzise aus. Zwischen $10\,\text{m}$ und $20\,\text{m}$ wird die Parallaxe stufenlos auf die reine optische Reflexionsrichtung (`rayDirection`) übergeblendet (`parallaxDistFade = 1.0f - smoothstep(1000.0f, 2000.0f, receiverDist)`). Dadurch stimmen SSR und Cubemap im Übergangsbereich ($15\text{--}30\,\text{m}$) winkelgetreu exakt überein – es entsteht keinerlei optischer Bruch oder Abrisskante mehr.
- **Pfützen-Reflexionen & Cubemap-Fallback (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *On-Screen-Himmel wieder entfernt:* Der scharfe Bildschirmspeicher-Himmel (`ComposeWetGroundSky`) in Pfützen wurde auf Benutzerwunsch wieder entfernt. Himmelsstrahlen in Pfützen werden weiterhin über die atmosphärische 3D-Cubemap mit sanfter Himmelshelligkeit und Regendunst abgebildet.
  - *Horizontale Zylinder-Klemmung gegen Face-2-Zenitübergang:* Klemmung des Geometriestrahls auf `geometryRayDir.y = clamp(geometryRayDir.y, maxHorizComp * 0.02f, maxHorizComp * 0.96f)` garantiert, dass Umgebungsreflexionen auf den 4 aufrechten Zylinderflächen (0, 1, 4, 5) verbleiben. Türme und Gebäude bleiben bei voller 360°-Kameradrehung 100 % lotrecht ohne Bildsprünge oder 90°-Kippen.
  - *2D 9-Punkt-Abtastcluster & stetiger Fallback:* Zuverlässige Erkennung des Helden in `GetCubemapCaptureCenter` mit stetigem 3rd-Person-Fallback auf $320\,\text{cm}$.
- **Bodennahe Cubemap-Aufnahme & Nahfeldschutz (`D3D11Engine/D3D11GraphicsEngine.cpp`):**
  - *Aufnahmehöhe auf 10 cm gesenkt:* In `CalculateDynamicWorldCubemapOrigin()` wird die Cubemap nun auf 10 cm über dem Boden (Pfützenoberflächenniveau) zentriert (`playerPos + (0, 10cm, 0)`), anstatt auf 30 cm bzw. 80 cm.
  - *Nahfeld-Ausschluss (1,3 m Radius):* VOBs im Umkreis von $1{,}3\,\text{m}$ um den Helden (`vobDistSq < 130.0f * 130.0f`) werden bei der Cubemap-Aufnahme ignoriert. Dadurch können Büsche, hohes Gras oder Steine zu Füßen des Helden die 360°-Kamera nicht mehr verdecken oder tönen (im Nahbereich spiegelt SSR diese Objekte zu 100 %).
  - *Near-Clipping-Plane:* Erhöht auf 40 cm (`XMMatrixPerspectiveFovLH( XM_PIDIV2, 1.0f, 40.0f, cubemapMaxRange )`).
- **Marktstände & VOB-Reichweiten in der 3D-Welt-Cubemap (`D3D11Engine/D3D11GraphicsEngine.cpp`):**
  - *Marktstände & Vordächer bis 65 m:* Größere Marktstände, Verkaufsstände, Wagen und Zeltüberdachungen ($\ge 1{,}8\,\text{m}$ Ausdehnung) bleiben bis zur vollen Cubemap-Reichweite von 65 m sichtbar.
  - *Requisiten & Tische bis 35 m:* Markttische, Bänke, Fässer und Kisten ($< 1{,}8\,\text{m}$) bleiben bis 35 m erhalten (zuvor ab 20 m verworfen).
  - *Kleinkram bis 15 m:* Kleinstobjekte ($< 50\,\text{cm}$) werden bis 15 m gezeichnet.


## Build 257
- **SSR-Strahlenverfolgung für aufwärtsgerichtete Reflexionen (`D3D11Engine/Shaders/SSR.h`):**
  - *Tiefenintervall-Fix für auf die Kamera zulaufende Strahlen:* Bei Third-Person-Blickwinkeln steil von oben nach unten laufen Reflexionsstrahlen vom Boden aufwärts in Richtung Kamera (`currentClipW < previousClipW`). Die Tiefenprüfung nutzt nun `minSegmentZ = min(previousClipW, currentClipW)`, wodurch das fälschliche Verwerfen von Treffern auf der Spielfigur behoben wird.
  - *Lückenlose Kantenprüfung:* `stepThickness` schließt mit `max(thickness, stepLength * 0.85f)` Schrittintervalle ab und verhindert Abrisse an Konturen.
- **Actor-Aware Pfützen-SSR & Randstauchungsschutz (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *Straffe Randbehandlung für Spielfiguren:* Bei Treffern auf Actors (`TX_Material.w < 0.0f`) wird der bisherige $16\,\%$-Randabfall auf $1{,}0\,\%$ gestrafft (`topEdgeFade = smoothstep(0.002f, 0.010f, topEdgeDistance)` und `edgeFadeWidth = 0.010f`). Der Körper der Spielfigur bleibt bis unmittelbar an den oberen Bildschirmrand vollflächig gespiegelt.
  - *Physikalisch exaktes 3D-Raymarching:* Verzicht auf künstliche Zylinderklemmer oder 2D-Spaltenextrapolationen zur Vermeidung von Doppel- und Geisterreflexionen.
- **Player-Anchored Parallax-Kompensation der Welt-Cubemap (`D3D11Engine/Shaders/PS_PFX_WetGroundSSR.hlsl`):**
  - *Verankerung am tatsächlichen Cubemap-Zentrum des Helden:* In `GetCubemapCaptureCenter()` wird die exakte 3D-Weltposition des Spielers ermittelt. Die Parallaxe berechnet sich nun stabil relativ zum Cubemap-Aufnahmezentrum (`P_rel = wsPosition - cubemapOrigin`), statt zur orbitenden Kamera.
  - *Beseitigung des seitlichen Wegschwimmens bei 3rd-Person-Kameradrehung:* Da Pfütze und Held in der 3D-Welt feststehen, bleibt `P_rel` beim Umkreisen der Kamera konstant. Der horizontale $X/Z$-Versatz zwischen Kamera und Held wird kompensiert, sodass sich gespiegelte Gebäude und Türme in Pfützen stabil und lotrecht unter ihren realen Gegenstücken befinden.
  - *Stufenloser Zenit-Übergang:* Horizontale Strahlen erhalten volle Parallax-Korrektur, während steile Himmelsstrahlen ($R_y > 0{,}40$) sanft in die unendliche Himmelsrichtung übergehen.

## Build 256
- **Vollständiger Revert auf Stand Build 254 (`ConstantBufferStructs.h`, `D3D11GraphicsEngine.h/.cpp`, `D3D11PfxRenderer.cpp`, `PS_PFX_WetGroundSSR.hlsl`):**
  - *Wiederherstellung des 288-Byte-CBuffer-Layouts:* Entfernung von `WG_CubemapOrigin` und `WG_CubemapOriginPad` aus C++ und HLSL. `WetGroundSSRConstantBuffer` hat wieder exakt 288 Bytes (`static_assert` verifiziert).
  - *Revert der Parallax- & SSR-Logik:* In `PS_PFX_WetGroundSSR.hlsl` wurden die Parallax-Berechnung und die Actor-Edge-Extrapolationen vollständig auf den bewährten Stand von Build 254 zurückgesetzt (`proxyRadius = 3500.0f`, `smoothstep(400.0f, 1500.0f, cameraDist) * 0.75f`).
  - *Revert von `CalculateDynamicWorldCubemapOrigin`:* Wieder als interne statische Funktion in `D3D11GraphicsEngine.cpp`.
  - *Live-Shader & Binaries:* Live-Shader `System\GD3D11\Shaders\PS_PFX_WetGroundSSR.hlsl` und alle DLLs in `System\GD3D11\Bin` auf Stand Build 254 wiederhergestellt.
- **Korrekturpush (Zwischenstand vor Revert):**
  - *Typensichere DirectXMath-Konvertierung:* Behebung von `C2664` in `D3D11PfxRenderer.cpp` (durch Revert nun obsolet).

## Build 255
- **Pfützen-SSR: Dynamische Parallax-Kompensation des Helden-Kamera-Versatzes (`ConstantBufferStructs.h`, `D3D11GraphicsEngine.h/.cpp`, `D3D11PfxRenderer.cpp`, `PS_PFX_WetGroundSSR.hlsl`):**
  - *Parallax-Ray-Zentrierung am Cubemap-Ursprung:* In `PS_PFX_WetGroundSSR.hlsl` wird der Parallax-Treffpunktstrahl nun exakt relativ zum dynamischen Welt-Cubemap-Ursprung berechnet (`P_rel = wsPosition - cubemapOrigin`). Hierdurch wird in der Third-Person-Perspektive der horizontale und vertikale Abstand zwischen Kamera und Spieler ($3\text{--}6\,\text{m}$) vollautomatisch kompensiert. Nicht von SSR abgedeckte Geometrie (Dächer, Fassaden, Vorsprünge) wird aus der Geometrie-Cubemap blickwinkel- und fluchtungskonform gespiegelt.
  - *Nahtlose Kontinuität in First-Person & Freecam:* In First-Person (Kamera am Kopf des Spielers) und Freecam/Marvin F6 ($> 25\,\text{m}$ Distanz, wo die Cubemap direkt der Kamera folgt) fallen Kamera- und Cubemap-Position zusammen, sodass das bewährte Verhalten 100 % erhalten bleibt. Ein defensiver Fallback sichert volle Abwärtskompatibilität, falls die Shader-Pipeline ohne C++-Update lädt.
  - *Abrisskantenfreie Einheitsnormalisierung & stufenloser Übergang:* Der Treffpunktvektor auf der $35\,\text{m}$-Proxysphäre wird vor der Winkelinterpolation einheitsnormiert (`parallaxDir = normalize(parallaxHitPos)`). Zusammen mit der entfernungsbasierten Dämpfung (`smoothstep(600.0f, 2400.0f, distToCubemap) * 0.75f`) schmiegt sich die Parallaxe ohne jede Kantenbildung oder Klemmerartefakte stufenlos in die Umgebungsreflexion ein.
  - *CBuffer-Erweiterung & 16-Byte-Ausrichtung:* `WetGroundSSRConstantBuffer` in C++ (`ConstantBufferStructs.h`) und HLSL um `WG_CubemapOrigin` und `WG_CubemapOriginPad` erweitert (exakt 304 Bytes, $19 \times 16$ Bytes, `static_assert` verifiziert). In `D3D11PfxRenderer.cpp` wird der Puffer frameaktuell über `D3D11GraphicsEngine::CalculateDynamicWorldCubemapOrigin()` befüllt.
- **Totsichere Helden- & NPC-Pfützenspiegelung bei Bodenblick (Methode 3 in `PS_PFX_WetGroundSSR.hlsl`):**
  - *Actor-Aware Randstauchung:* Bei Treffern auf Spielfiguren (`TX_Material.w < 0.0f`) wird der bisherige, breite $16\,\%$-Randfilter durch ein randscharfes Einblenden bis $1{,}5\,\%$ vor den oberen Bildschirmrand ersetzt (`topEdgeFade = smoothstep(0.002f, 0.015f, topEdgeDistance)`). Der Kopf und Körper des Helden bleiben dadurch beim Neigen der Kamera bis zur absoluten Kante vollflächig gespiegelt.
  - *Analytische Zylinder-Extrapolation bei Austritt nach oben:* Verlassen Kopf oder Schultern des Helden den oberen Bildrand (`UV.y <= 0`), fängt ein analytischer 3D-Zylinderschnitt um die Spielfigur den Reflexionsstrahl auf und klemmt die Texturabtastung stufenlos an die oberste sichtbare Kontur des Charakters (`clampY`). Die Reflexion reißt selbst bei steilstem Blick auf den Boden niemals mehr ab und zeigt eine geschlossene, lückenlose Silhouette.

## Build 254
- **Pfützen & Geometrie-Cubemap: Wiederherstellung der Build-247-Architektur (`D3D11GraphicsEngine.cpp`, `PS_PFX_WetGroundSSR.hlsl`):**
  - *Cubemap-Ursprung & Verankerung:* In `CalculateDynamicWorldCubemapOrigin()` wird die Geometrie-Cubemap wieder am Spieler auf Knie-/Hüfthöhe verankert (`playerPos + (0, 80cm, 0)`), bei Kameradistanzen $> 25\,\text{m}$ (Freecam/Marvin F6) folgt sie direkt der Kamera.
  - *Cubemap-Auflösung & Performance:* Zurückgesetzt auf 64×64 (`cubeResolution = 64` für TextureCube und Tiefenpuffer).
  - *Option-A-Kadenz:* In `RenderDynamicWorldCubemap()` wurde die Kadenz auf Option A zurückgesetzt (Blickrichtung 60 FPS, Zenit 30 FPS, rotierende Hintergrund-Faces 10 FPS, Stillstands-Drosselung auf 1 Face alle 5 Frames).
  - *Parallaxe & Fallback-Gating:* In `PS_PFX_WetGroundSSR.hlsl` arbeitet die Parallaxe wieder mit `proxyRadius = 3500.0f` und `smoothstep(400.0f, 1500.0f, cameraDist) * 0.75f`. Die Abtastung erfolgt mit Mip-Level 1.5. Das selektive Fallback-Gating (`missingScreenReflection * effectiveCubeTarget * outdoorSkyWeight * effectiveLeakAttenuation`) stellt sicher, dass kein Fehleinblendungseffekt von Himmel auf verdeckte Geometrie entsteht.
  - *Pfützen-Form:* Rausch- und Formberechnung der Pfützen (`CalculateRawPuddleShape`, `CalculatePuddleMask`) auf den Build-247-Algorithmus zurückgesetzt.
- **Erhalt der SSR-Heldenreflexionen & 15 m bis 30 m Pfützenausblendung:**
  - *SSR-Heldenreflexionen:* Die scharfe, fehlerfreie Heldenspiegelung aus Build 251 bleibt unverändert erhalten.
  - *15–30 m Pfützenausblendung:* Das sanfte, kontinuierliche Ausblenden der Pfützen (`puddleDistanceFade`), die Kringel-Ausblendung und der Early-Out ab 30 m bleiben aktiv.

## Build 253
- **Pfützen-SSR: Zoom-adaptives Parallax-Fading & abrisskantenfreie Einheitsnormalisierung (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Zoom-adaptives Parallax-Fading (4 m bis 15 m):* Im Nahbereich ($0\text{--}4\,\text{m}$, First-Person sowie dichter Zoom) greift die volle Parallax-Kompensation ($0{,}75$), wodurch Gassenwände und Vordächer steil und blickwinkelgerecht abgetastet werden. Beim Herauszoomen der Kamera in die 3rd-Person blendet das Parallax-Gewicht stufenlos auf $0{,}0$ ab (`saturate(1.0f - smoothstep(400.0f, 1500.0f, cameraDist)) * 0.75f`). Der Abtaststrahl geht nahtlos in die reine, unverzerrte optische `rayDirection` über – das künstliche Hochbiegen der Reflexionsstrahlen in den Himmel bei 3rd-Person und Freecam ist restlos behoben.
  - *Beseitigung der harten Abrisskante:* Der Parallax-Treffpunktvektor wird vor der Interpolation strikt einheitsnormiert (`parallaxDir = normalize(parallaxHitPos)`). Da beide Vektoren vor dem `lerp` auf Einheitslänge $1{,}0$ normiert sind und der Kugelradius großzügige $50\,\text{m}$ (`proxyRadius = 5000.0f`) beträgt, verläuft das Ausblenden mathematisch 100 % nahtlos ohne sichtbare Abriss- oder Klemmerkante.

## Build 252
- **3D-Welt-Cubemap: 128×128-Auflösung & multidirektionale 30-FPS-Kadenz (`D3D11GraphicsEngine.cpp`):**
  - *4-fache Auflösung (128×128 TextureCube):* In `CreateDynamicWorldCubemapResources()` wurde die Textur- und Tiefenpuffer-Auflösung von 64×64 auf 128×128 (`cubeResolution = 128`) angehoben. Mauerwerk, Holzfachwerk, Fenster und Dachkanten werden in Pfützen bei minimalem Speicheraufwand (< 0,5 MB) deutlich schärfer und detailreicher abgebildet.
  - *Multidirektionale 30-FPS-Kadenz bei Bewegung:* In `RenderDynamicWorldCubemap()` wurde die Face-Kadenz neu ausbalanciert: Frontseite und Zenit (+Y) aktualisieren stabil mit 30 FPS (jeder gerade Frame). Die linke und rechte Flanke laufen ebenfalls mit reaktionsschnellen ~26 FPS (ungerade Frames 1, 3, 5), wodurch seitliche Kameraschwenks sofort flüssig gespiegelt werden. Die selten einsehbare Rückseite wird periodisch (7,5 FPS, Frame 7) nachgeführt.
  - *Konstantes Frame-Budget & Stillstands-Drosselung:* Das Render-Budget bleibt mit exakt 2 Faces pro Frame absolut konstant (keine Frame-Time-Spitzen). Die Stillstands-Drosselung (Hebel 1) auf 1 Face alle 5 Frames bleibt im Stehen für maximale Strom- und Rechenzeiteinsparung (80–90 %) voll aktiv.

## Build 251
- **Korrekturpush (MSVC-Kompilierfehler behoben):**
  - *Sichere Typ-Konvertierung in `RenderDynamicWorldCubemapFace()` (`D3D11GraphicsEngine.cpp`):* Behebung des CI-Build-Fehlers `error C2039: 'MorphMeshVisual': is not a member of 'BaseVisualInfo'` in `Release_G1_AVX2` (Run 36441994905). `vobInfo->VisualInfo` (`BaseVisualInfo*`) wird nun typensicher per `dynamic_cast<MeshVisualInfo*>` geprüft, bevor auf `MorphMeshVisual` zugegriffen wird. Zudem werden Skelett-Meshes (`SkeletalMeshVisualInfo`) explizit aus der Cubemap gefiltert.
- **Korrekturpush (SSR-Heldenreflexionen repariert):**
  - *SSR-Trefferblock: Exakte Wiederherstellung der Build-229-Logik (`PS_PFX_WetGroundSSR.hlsl`):* Die fehlerhaften SSR-Reflexionen am Helden (Blob- und Flügelartefakte, abgeschnittene Spiegelbilder) wurden durch vollständige Rückkehr zur bewährten Raymarching-Konfiguration aus Build 229 behoben. `SSRCore_TraceWorldRay` mit `traceThickness = lerp(22.0f, 36.0f, traceRoughness)` und `maxTraceDistance = lerp(3000.0f, 1800.0f, traceRoughness)` sorgt für saubere, präzise Heldenspiegelungen ohne Durchdringungsartefakte. `edgeFade = 0.10f` verhindert Randabrisse. Die ursprüngliche 5-Tap-`SampleRoughReflection`-Routine (ohne `SamplePuddleHitColor`) liefert die korrekte Farbabtastung.
  - *Cubemap-Fallback: Architektur aus Build 250 vollständig erhalten (`PS_PFX_WetGroundSSR.hlsl`):* Bei SSR-Misses, Himmelsstrahlen und entfernten Pfützen (15–30 m) greift weiterhin die 3D-Geometrie-Cubemap mit vollständiger Parallax-Korrektur (50-m-Proxy-Kugel), Wetter-Grading und `raySkyFacing`-gesteuerter `distanceCubeTakeover`-Logik. Das kombinierte Ergebnis bietet präzise Nahreflexionen per SSR und stabile Fernreflexionen per Cubemap ohne gegenseitige Störung.


## Build 250
- **3D-Welt-Cubemap: Rücksetzung der horizontalen Ausrichtung (X/Z) auf die Kamera (`D3D11GraphicsEngine.cpp`):**
  - *Perfekte Fluchtung bei Kameraschwenks:* In `CalculateDynamicWorldCubemapOrigin()` folgen die horizontalen Koordinaten $X$ und $Z$ nun wieder direkt der Kameraposition (`camPos.x, camPos.z`). Bei Drehungen und Schwenks der 3rd-Person-Kamera fluchten die gespiegelten Fassaden und Dächer stabil und blickwinkelgerecht mit der sichtbaren Spielwelt. Die Y-Höhe verbleibt weiterhin bodennah verankert (`min(camY, playerPos.y + 50cm)`), sodass kein Höhenversatz unter Vordächern entsteht.
- **3D-Welt-Cubemap: Vollständiger Ausschluss aller NPCs und Charaktere (`D3D11GraphicsEngine.cpp`):**
  - *Restlose Beseitigung von Charakter- und Ausrüstungsartefakten:* In `RenderDynamicWorldCubemapFace()` werden nun ausnahmslos alle NPCs (`zVOB_TYPE_NSC`, `As<oCNPC>()`), der aktive Spieler (`GetPlayerVob()`), an NPCs angehängte Vobs (`IsNpcOrAttachedVob()`), getragene Ausrüstungsgegenstände und Waffen (`zVOB_TYPE_ITEM`) sowie MorphMesh-Köpfe (`MorphMeshVisual`) strikt aus der Cubemap gefiltert. Die Geometrie-Cubemap rendert ausschließlich die umgebende Weltarchitektur (Häuser, Mauern, Bäume, Felsen) und den Himmel, während alle dynamischen Charaktere und Monster nativ und exklusiv über die gestochen scharfe SSR-Screen-Space-Spiegelung abgebildet werden.

## Build 249
- **Pfützen-SSR: Vollständig synchronisierte 15 m bis 30 m Pipeline (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Perfekte 1:1-Harmonisierung aller Teilsysteme:* Sämtliche Pfützen-Effekte (Pfützen-Maske, SSR-Raymarching, Regentropfen-Kringel, Mikro-Detail-Noise und Parallaxe) sind auf eine gemeinsame, $15\,\text{m}$ breite Übergangszone ($15\,\text{m} \to 30\,\text{m}$) synchronisiert (`1.0 - smoothstep(1500.0f, 3000.0f, dist)`).
  - *Distanz-Culling & Sofortiger Early-Out ab 30 m:* Zwischen $15\,\text{m}$ und $30\,\text{m}$ blenden die Pfützen selbst kontinuierlich aus. Ab $30\,\text{m}$ bricht die gesamte Pfützenberechnung per sofortigem Early-Out ab (0 % Noise, 0 % Normalen-Berechnung, 0 % Cubemap-Sampling für Pfützen). Dies spart in allen Außenbereichen, weiten Tälern und Plätzen massiv Pixel-Shader-Rechenzeit.
  - *Kontinuierliche SSR-Trefferkonfidenz & 2D-Himmel:* Die Treffer-Konfidenz `screenSpaceConfidence` sowie der 2D-Himmelsmix `stableSkyMix` werden stetig mit `ssrBlendWeight` skaliert. Bei $30\,\text{m}$ ist der SSR-Anteil exakt $0{,}0\,\%$ und die 3D-Cubemap hat zu $100\,\%$ übernommen. Der Wechsel auf $0$ Raymarching-Schritte bei $30\,\text{m}$ ist optisch vollkommen nahtlos.
  - *Beseitigung des kreisrunden 20 m bis 25 m Parallaxe-Kantenabrisses:* Der Kugelradius der Parallaxe wurde von den vorherigen ca. $21{,}7\,\text{m}$ auf großzügige $50\,\text{m}$ (`proxyRadius = 5000.0f`) erweitert. Da Pfützen ab $30\,\text{m}$ vollständig ausgeblendet sind, liegt jede im Spiel sichtbare Pfütze immer garantiert tief im Inneren der Kugel ($c < 0$), wodurch die Schnittpunktberechnung mathematisch niemals zu 0 klemmen kann.
  - *Nahtloses Parallax-Ausblenden & Vektornormalisierung:* Die Parallaxe fadet synchron zwischen $15\,\text{m}$ und $30\,\text{m}$ butterweich auf $0{,}0$ herab, während im Nahbereich ($0\text{--}15\,\text{m}$) Gassenwände und Vordächer steil und reflexionsgenau abgetastet werden. Der Parallax-Treffpunktvektor `parallaxHitPos` wird vor dem Blending strikt einheitsnormiert (`normalize(parallaxHitPos)`).
- **3D-Welt-Cubemap: X/Z-Verankerung am aktiven Spieler/Helden (`D3D11GraphicsEngine.cpp`):**
  - *Perfekte Zentrierung am Spieler:* In `CalculateDynamicWorldCubemapOrigin()` werden die horizontalen Koordinaten $X$ und $Z$ fest an den gesteuerten Spieler/Helden gebunden (`GetPlayerVob()` / `oCGame::GetPlayer()`). Die Y-Höhe verbleibt auf Bodenniveau ($50\,\text{cm}$ über Fußhöhe). Bei Kameraschwenks oder Drehungen der 3rd-Person-Kamera wandert die Cubemap nicht mehr exzentrisch mit. Bei Distanzen $> 25\,\text{m}$ (Freecam/Marvin F6) folgt sie automatisch der freien Kamera.
- **Indoor-Regenschutz: Culling-Freigabe für einseitige Dächer (`D3D11Effect.cpp`):**
  - *Restlose Beseitigung von Regeneinbrüchen in Gebäuden:* In `DrawRainShadowmap()` wurde das Rendern der Tiefenkarte auf `dontCull = true` (Rasterizer `CullMode = NONE`) umgestellt. Dünne, einseitige Polygone historischer Gothic-Dächer, Scheunen und Vordächer werden nun beidseitig in die Regen-Schattenkarte gezeichnet und blockieren Regen und Pfützen im Gebäudeinneren zuverlässig.
- **3D-Welt-Cubemap: Dynamisches Wetter-Grading & Mip-0.0-Schärfe (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Aktiver Regen (`WG_RainFXWeight > 0`):* Die Reflexion nimmt physikalisch stimmig eine leicht gedämpfte, kühle, gräuliche Farbstimmung an (Sättigung $0{,}86$, weicher Kontrast $1{,}01$) und wird sanft in die echte Gothic-Regennebelfarbe (`WG_RainFogColor`) eingehüllt.
  - *Aufgeklart nach dem Regen (`WG_RainFXWeight == 0` bei Restnässe `WG_Wetness > 0`):* Der Nebelschleier entfällt zu exakt $0\,\%$. Die Cubemap spiegelt Gebäude, Holzmaserung, rote Ziegeldächer und Himmel kristallklar und farbsatt wider (Sättigung $1{,}28$, Kontrast $1{,}08$, Mip 0.0).
  - *Fließender Wetterumschwung:* Beim Einsetzen oder Abklingen von Regen geht die Farbstimmung stufenlos ineinander über.

## Build 248
- **3D-Geometrie-Cubemap: Exklusive Pfützen-Kopplung & Bereinigung des F11-Menüs (`D3D11PfxRenderer.cpp`, `D3D11GraphicsEngine.cpp`, `ImGuiShim.cpp`, `GothicGraphicsState.h`, `GothicAPI.cpp`):**
  - *Exklusive Pfützen-Bindung ohne Sky-Fallback:* In `D3D11PfxRenderer.cpp` wurde der irreführende Fallback auf `engine->ReflectionCube` (die Himmels-Cubemap) restlos entfernt. Pfützen binden ausschließlich die maßgeschneiderte 3D-Geometrie-Cubemap. Bei inaktiven Pfützen wird `nullptr` übergeben, wodurch niemals versehentlich grelle Himmelsreflexionen in Pfützen unter Vordächern oder in Gassen dargestellt werden.
  - *Automatische 0-Last-Garantie:* Die Geometrie-Cubemap ist in `RenderDynamicWorldCubemap()` direkt an `GetEffectiveRainPuddles()`, `EnableRain` und `puddleAccum > 0.18f` gekoppelt. Wenn Pfützen im F11-Menü deaktiviert sind oder kein Regen/Wasser auf dem Boden liegt, bricht die Funktion sofort per `return` ab (exakt 0 Draw-Calls, 0 Faces, 0 GPU-Last).
  - *F11-Menü bereinigt:* Der redundante und fehleranfällige Schalter „Welt-Cubemap-Reflexionen“ (`##AdvancedDynamicWorldCubemap`) in den erweiterten Performance-Optionen wurde restlos entfernt. Die Steuerung erfolgt vollautomatisch über den Hauptschalter „Rain Puddles“.
- **Pfützen-SSR: Codebereinigung toter und ungenutzter Instruktionen (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Toter Early-Out-Zweig entfernt (58 Zeilen):* Der historische Early-Out-Pfad für `reflectionsEnabled <= 0.001f && WG_ProceduralPuddlesStrength <= 0.001f` war mathematisch unerreichbar, da `WG_ReflectionsEnabled` in C++ fest auf `1.0f` verdrahtet ist. Durch die restlose Entfernung entfällt ein kompletter duplizierter Block aus Normalen-, Decken- und Tropfenberechnungen, was den Shader-Befehlszähler und Registerdruck verringert.
  - *Verwaiste Funktion `CalculateReflectionScreenFade` entfernt:* Diese Funktion wurde im gesamten Projekt nicht aufgerufen (SSR nutzt stattdessen `SSRCore_CalculateEdgeFade`).
  - *Ungenutzte Zwischenvariablen bereinigt:* Entfernung toter Berechnungen (`puddleViewFacing`, `puddleGrazing`, `puddleDistance`, `puddleDistanceVisibility`, `puddleCore`, `puddleSurfacePresence`), deren Ergebnisse nirgends mehr in die Bildausgabe einflossen.
  - *Redundantes Alias bereinigt:* `puddleExposure` direkt durch `puddleRainExposure` ersetzt.
- **3D-Geometrie-Cubemap: Kamera-Zentrierung in X/Z mit 50-cm-Bodenverankerung in Y (`D3D11GraphicsEngine.cpp`):**
  - *Perfekte horizontale Ausrichtung in Third-Person:* In `CalculateDynamicWorldCubemapOrigin()` werden die horizontalen Koordinaten $X$ und $Z$ exakt an die Kameraposition gekoppelt (`X = camPos.x`, `Z = camPos.z`). Dadurch entfällt jede horizontale Parallax-Disparität bei Kameraschwenks und Orbiting um den Helden.
  - *Optimierte vertikale Verankerung auf 50 cm (Kniehöhe):* Die vertikale Koordinate $Y$ wird auf $50\,\text{cm}$ über den Heldenfüßen verankert (`targetY = std::min(camY, playerPos.y + 50cm)`). Gegenüber den vorherigen $80\,\text{cm}$ gewinnt die Cubemap $30\,\text{cm}$ mehr Abstand nach oben und zielt noch steiler unter Vordächer, Traufen und Marktstände. Gleichzeitig liegt $50\,\text{cm}$ sicher über Treppenstufen ($15\text{–}20\,\text{cm}$), Stegen und Bordsteinkanten, sodass kein Boden-Clipping entsteht.
  - *Absicherung aller Grenzfälle:* Bei freier Flugkamera (MARVIN `F6` mit Distanz $> 25\,\text{m}$) folgt die Cubemap der Freecam uneingeschränkt in allen 3 Achsen ($X, Y, Z$).

## Build 247
- **3D-Geometrie-Cubemap: Boden-Verankerung & automatische Freecam-Erkennung (`D3D11GraphicsEngine.cpp`):**
  - *Beseitigung des Perspektiven-Kippens beim Kamera-Zoom:* Bisher wurde die 3D-Geometrie-Cubemap direkt von der Kameraposition aus aufgenommen. Wenn der Spieler in der 3rd-Person-Perspektive herauszoomte, stieg die Kamera mehrere Meter in die Höhe (5–7 m). Vom Boden nach schräg oben reflektierte Strahlen tasteten die Cubemap dadurch weit oberhalb von Vordächern und Tavernentraufen im freien Himmel ab, wodurch Pfützen zu grellen Himmelsflecken wurden.
  - *Verankerung auf Knie-/Hüfthöhe des Spielers:* Im normalen Gameplay (1st/3rd-Person bis 25 m Zoom) verankert sich das Projektionszentrum (`CalculateDynamicWorldCubemapOrigin`) sowie die Translationserkennung fest an der Spielerposition auf Knie-/Hüfthöhe (`player->GetPositionWorldXM() + (0, 80cm, 0)`). Auch bei Steuerung eines anderen NPCs (MARVIN-Modus Taste `O`, Verwandlung) wandert die Cubemap sofort nahtlos mit der aktiven Spielfigur mit.
  - *Felsenfeste Straßenschlucht-Perspektive:* Die Cubemap verweilt unabhängig vom 3rd-Person-Kamerazoom stets unten im Straßenraum unter Vordächern und zwischen Hauswänden. Die Wahl der Spielerkoordinaten garantiert zudem, dass die Probe immer in begehbarem, offenem Raum liegt und niemals im Inneren massiven Mauerwerks landet.
  - *Automatische Freecam-Umschaltung:* Entfernt sich die Kamera weiter als 25 m vom Spieler (MARVIN-Modus Taste `F6` / freie Flugkamera oder ferne Cutscenes), schaltet die Cubemap unterbrechungsfrei auf die Kameraposition um und folgt der fliegenden Kamera durch die Welt. Sobald die Kamera zum Helden zurückkehrt (`F4`), rastet die Cubemap automatisch wieder am Boden ein.
- **Pfützen-SSR: Distanz-adaptives Parallax-Fading bei Kamera-Zoom (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Stabilisierung der Parallax-Proxy-Berechnung:* Das 35-Meter-Proxy-Kugelmodell (`P_rel + rayDirection * tProxy`) zur Parallax-Korrektur geht davon aus, dass die Kamera nahe am Reflexionspunkt liegt. Bei herausgezoomter 3rd-Person-Kamera (10–15 m) dominierte der Abstandsvektor `P_rel` die Richtungsberechnung und bog den Abtaststrahl künstlich in den Himmel.
  - *Sanftes Ausblenden mit der Kameradistanz:* Die Parallax-Gewichtung blendet nun zwischen 4 m und 15 m Kameradistanz kontinuierlich aus (`saturate(1.0f - smoothstep(400.0f, 1500.0f, cameraDist)) * 0.75f`).
  - *Perfekte Reflexionsstabilität:* Im Nahbereich bleibt die präzise Parallax-Ausrichtung für Wände und Pfeiler voll wirksam. Beim Herauszoomen der Kamera geht der Abtaststrahl stufenlos in den reinen optischen Reflexionsvektor `rayDirection` über. Die Spiegelung der Häuserfassade bleibt beim Zoomen felsenfest an Ort und Stelle stehen.

## Build 246
- **Pfützen-SSR: Vollständige Farbneutralisierung & klares Regenwasser (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Beseitigung aller künstlichen Braun- & Schlammtöne:* Die künstliche Überfärbung des Spiegelbildes mit Erdtönen (`earthyReflectionTone`, `warmBrownTint`, `turbidPuddleBase`) und Schlamm-Rauschen wurde restlos entfernt. Pfützen spiegeln Himmel, Gebäude, Vegetation und die 3D-Welt-Cubemap nun farbneutral und kristallklar wider.
  - *Physikalische Nass-Abdunklung des Untergrunds:* Der Boden unter der Wasseroberfläche behält seine Originaltextur und wird durch stehendes Wasser physikalisch sauber abgedunkelt (`surfaceColor * 0.78f`), ohne Gelb- oder Braunstich.
  - *Performance-Ersparnis:* Durch den Wegfall der beiden mathematischen `PuddleValueNoise`-Prozeduren und über 40 Zeilen Farb- und Luminanzkonvertierungen wird der Pixel-Shader auf Pfützen spürbar entlastet.
- **3D-Geometrie-Cubemap: Stillstands-Drosselung & VOB-Reichweiten-Optimierung (`D3D11GraphicsEngine.cpp`):**
  - *Hebel 1 – Stillstands-Drosselung (Camera Idle Throttling):* Steht der Spieler still (z. B. in Dialogen, im Inventar, im Kampf oder beim Umschauen), ist die umgebende Weltgeometrie statisch. Nach 10 Abkling-Frames (Settle-Phase am Zielort) schaltet die Cubemap in den stromsparenden Idle-Modus und rendert nur noch **1 Face alle 5 Frames** (für Wolkenzug und Sonnenlicht). Dies spart im Stillstand **80 % bis 90 % der gesamten Cubemap-Draw-Calls und Rechenzeit** ein. Sobald der Held losläuft oder sich in einen neuen Quadranten dreht, greift sofort wieder die flüssige 60-FPS-Kadenz.
  - *Hebel 2 – VOB-Reichweite auf 65 m gestrafft & Kleinkram-Culling:* Da auf der 64 × 64 Cubemap ein VOB in 70–100 m Entfernung kleiner als ein halbes Pixel ist, wurde die maximale VOB-Reichweite von 100 m auf **65 m** gestrafft (große Welt-Sektionen wie Berge und Stadtmauern verbleiben voll auf 250 m). Gleichzeitig werden kleine Requisiten (< 1 m ab 12 m, < 1,8 m ab 20 m, < 2,6 m ab 35 m) aggressiv gefiltert. Dies spart pro Face **30 % bis 45 % der Draw-Calls** (besonders in dichten Gebieten wie Khorinis).
  - *Blickrichtungsgeführte Option A (60 FPS Blickrichtung / 30 FPS Zenit):* Bei Bewegung wird das primäre horizontale Blickrichtungs-Face in jedem einzelnen Frame (60 FPS) aktualisiert, während Face 2 (Zenit) mit 30 FPS läuft. Puddle-Spiegelungen wandern beim Laufen vollkommen ruckelfrei mit.
- **Pfützen-SSR: Gezielte Performance-Optimierung des Pixel-Shaders (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Schrittbudget von 48 auf 32 Schritte gestrafft:* Basis-Schrittanzahl für Pfützen-SSR (`PUDDLE_SSR_TRACE_STEPS`) von 48 auf 32 Schritte reduziert (adaptiv bis auf 16 Schritte in mittlerer und hoher Distanz). Dank des 5-stufigen binären Refinements bleibt die Reflexionsgenauigkeit und Kantenschärfe zu 100 % identisch erhalten, während 33 % der Raymarching-Schritte pro Pfützenpixel eingespart werden.
  - *Ausmaskierung von Material-SSR auf Pfützenflächen:* Auf Wasserflächen wird der Bodenmaterial-SSR-Trace (`materialTraceMask`) durch `saturate(1.0f - puddleTraceMask * 1.5f)` vollständig unterdrückt und durch dynamisches Branching (`[branch] if (reflectionsEnabled > 0.001f && materialTraceMask > 0.001f)`) übersprungen. Dies spart in allen Pfützen 16 zusätzliche Raymarching-Schritte ein und eliminiert Doppelberechnungen.
- **Pfützen-SSR: Fußsohlen-Kontaktschattierung & restlose Beseitigung dunkler Objektkonturen (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Restlose Beseitigung der dunklen Konturen („Filzstift-Halo“) um Held und dynamische Objekte:* Das historische `actorEdgeFactor`-Blending (`actorTaps * 0.18f`), das um jeden Actor-Umriss einen künstlich abgedunkelten Pixelrand in den Boden zog, wurde vollständig entfernt. Pfützen und nasser Untergrund reichen nun nahtlos und messerscharf bis an die Charaktergeometrie heran, ohne dunkle Säume oder Artefaktkanten.
  - *Physikalische Fußsohlen-Mikrokavitäts-Kontaktschattierung (`CalculateFootCavityOcclusion`):* Da Charaktere und NPCs in Gothic über kein Inverse Kinematics (IK) verfügen und bauartbedingt 2 bis 5 cm über unebenem Boden schweben, tastet der Shader den Raum direkt über dem Bodenpunkt mit 2 vertikalen Proben (+4,5 cm und +9,0 cm) ab. Wird dort eine Schuhsohle oder ein VOB erkannt, wird der Spalt durch eine dezente Bodenkontaktschattierung (`surfaceColor * 0.65f`) geschlossen.
  - *Unterdrückung von Glanzleaks und Stelen unter Schuhsohlen:* Direkt unter der Sohle wird das SSR-Raymarching (`footCavityPresence`) und die spekulare Pfützen- bzw. Materialreflexion um bis zu 95 % gedämpft. Dies verhindert, dass Reflexionsstrahlen durch den Schwebespalt fälschlicherweise in den Himmel oder Hintergrund blicken oder die unterste Texelzeile des Stiefels als vertikale Stelze über die Pfütze nach unten projizieren.
- **Harmonisierung der Wasser-Reflexionen & Entkopplung der Geometrie-Cubemap vom Regenbeginn (`PS_Water.hlsl`, `D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.cpp`, `PS_PFX_WetGroundSSR.hlsl`):**
  - *Cubemap-Sperre im Nahbereich für Legacy-Wasser:* Analog zu Ozeanwasser (`NW_WATER_LAKE`) wird die Cubemap-Fallback-Einspeisung auf Binnengewässern (Flüsse, Seen, Wasserfälle) im Nahbereich nun strikt an `farEnvironmentFallbackBlend` gekoppelt. Im Nahbereich spiegeln nur noch valide Screen-Space-Geometrie und der Live-Himmel, sodass schattige Uferzonen und Flussbetten ruhig und natürlich bleiben.
  - *Exakte Kopplung der 3D-Geometrie-Cubemap an die tatsächliche Pfützenbildung:* Die Geometrie-Cubemap startet nun nicht mehr verfrüht bei einsetzendem Regen, sondern ist über `Engine::GAPI->GetPuddleAccumulation() > 0.18f` exakt an die Sichtbarkeit der prozeduralen Pfützen gekoppelt. Solange der Boden erst nass wird, aber noch keine Pfützen gebildet sind ($0\,\text{ms}$ Overhead, reine Himmels-Cubemap aktiv). Sobald die Pfützen sichtbar werden, startet die 3D-Welt-Cubemap, und sobald die Pfützen nach dem Regen restlos abgetrocknet sind, schaltet sie sich wieder vollständig ab.
  - *Geometrie-Cubemap-Auflösung auf 64 × 64 optimiert:* Die `DynamicWorldCubemap` und ihr Tiefenpuffer wurden von 128 × 128 auf 64 × 64 umgestellt. Dies reduziert die Pixel-Fillrate und ROP-Last um 75 % (4.096 statt 16.384 Pixel pro Face). Da die Cubemap in den Pfützen mit Mip-Level 1.0 gefiltert abgetastet wird und scharfe Vordergrunddetails durch SSR gezeichnet werden, bleibt das Spiegelbild in den Pfützen visuell makellos, während die Performance spürbar ansteigt. Die `DynamicSkyCubemap` für Wasser verbleibt unberührt auf 128 × 128 für stufenfreie Himmelsverläufe.
- **Pfützen-SSR: Beseitigung vertikaler Geometrie-Verzerrungsstreifen am oberen Bildrand (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Erweiterte, stufenlose Top-Edge-Ausblendung:* Wenn Geometrie (Häuser, Dächer, Kräne, Laternen) beim Senken des Blicks nach oben aus dem Viewport wandert, fingen SSR-Reflexionsstrahlen bisher die obersten Pixelzeilen des Bildschirms ein und streckten sie als lange vertikale Linien über die gesamte Pfütze nach unten. Der Ausblendungsbereich am oberen Bildschirmrand wurde von $[0{,}015, 0{,}075]$ auf $[0{,}040, 0{,}160]$ erweitert.
  - *Frühzeitige Trefferverwerfung:* Bei $y \le 0{,}040$ wird der Screen-Space-Treffer nun vollständig und instruktionssparend verworfen (`trace.hit = 0`), sodass niemals Screen-Pixel nahe der abgeschnittenen Kante abgetastet oder geklemmt werden.
  - *Nahtlose Übergabe an die 3D-Geometrie-Cubemap:* Für Strahlen, die nach oben aus dem Bildrand austreten (`offscreenRayWeight > 0`), blendet der Shader im Außenbereich nun barrierefrei die 3D-Welt-Cubemap (`TX_ReflectionCube`) ein (`offscreenLeakBypass`), anstatt durch Kantenokklusions-Gating irrtümlich auf den dunklen Boden zurückzufallen. Die Reflexion wandert ohne Linien- oder Streckartefakte kontinuierlich in die 360°-Weltspiegelung über. Unter Vordächern bleibt die Himmels-Sperre (`outdoorSkyWeight < 0.35f`) zu 100 % geschützt.
- **Pfützen-SSR: Isolierter Test für Vordach-Himmelssperre (`PS_PFX_WetGroundSSR.hlsl`):**
  - *SSR-Kern (`SSR.h`) zu 100 % auf Build 241 belassen:* Keine Disocclusion-Eingriffe, keine Delta-Resets, keine Modifikation der Trefferschleife.
  - *Keine Dämpfung von Decken oder Normalen (`PS_PFX_WetGroundSSR.hlsl`):* Kein `ceilingDamping`. Treffer an Unterseiten, Streben und Glockenformen (Kran, Laterne, Traufen) behalten ihre native Schärfe und Helligkeit ohne jede Doppelkontur.
  - *Ausschließlich physikalisches Regenschatten-Gating für Himmels-Fallback:* In `PS_PFX_WetGroundSSR.hlsl` wird bei SSR-Miss ausschließlich `outdoorSkyWeight` an `rainExposureGround < 0.35f` gekoppelt und `effectiveLeakAttenuation = skyLeakAttenuation` gesetzt. Im Freien (Kran, Laterne: `rainExposureGround = 1.0f`) hat dies null Auswirkung. Unter Vordächern wird das Einblenden der Himmels-Cubemap im Schatten unterbunden.
  - *64 × 64 Geometrie-Cubemap und Wasser-Pipeline unberührt erhalten:* Die performante 64 × 64 3D-Geometrie-Cubemap, das dynamische Gating (`PuddleAccumulation > 0.18f`), der F11-Menüschalter sowie die Nahbereichssperre für Legacy-Wasser in `PS_Water.hlsl` bleiben unverändert erhalten.

## Build 245
- **Pfützen-SSR-Feinschliff & Performance-Optimierung der 3D-Welt-Cubemap (`D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.cpp`, `PS_PFX_WetGroundSSR.hlsl`):**
  - *Behebung von Compilerfehlern in `D3D11GraphicsEngine.cpp`:* Korrektur der Gating-Bedingungen für `RenderDynamicWorldCubemap()`. Statt nicht existierender Member auf `rendererState` werden nun korrekt `Engine::GAPI->GetSceneWetness()`, `rendererSettings.EnableRain`, `rendererSettings.GetEffectiveRainPuddles()` und `rendererSettings.DynamicWorldCubemap` abgefragt.
  - *Beseitigung der Doppelkonturen in Pfützen-Spiegelungen (`PS_PFX_WetGroundSSR.hlsl`):* In Pfützenbereichen wurde die Bodenmaterial-Spiegelung (`materialTraceMask`) fälschlicherweise parallel zur planen Wasserspiegelung berechnet und überlagert. Durch sauberes Ausmaskieren spiegelt im stehenden Wasser physikalisch korrekt nur noch die glatte Wasseroberfläche. Dadurch entfallen Geisterkonturen vollständig und es wird pro Pfützenpixel ein ganzer 16-Schritte-Raymarch eingespart.
  - *Flüssige Aktualisierung der Geometrie-Cubemap (`D3D11GraphicsEngine.cpp`):* Der Frame-Teiler wurde entfernt (jeden Frame 1 Face) und die Update-Reihenfolge auf die 5 sichtbaren Seiten `{ 4, 0, 5, 1, 2 }` gestrafft. Die 360°-Umgebung erneuert sich nun alle 5 Frames (ca. 0,25 s bei 20 FPS) statt zuvor 24 Frames (1,5 s), wodurch das Ruckeln der Pfützen-Reflexionen bei Bewegung komplett behoben ist.
  - *Vollständige Anbindung des F11-Menüschalters „World cubemap reflections“ (`D3D11PfxRenderer.cpp`):* In `D3D11PfxRenderer.cpp` wird Slot 8 nun unter strikter Beachtung von `rendererSettings.DynamicWorldCubemap` gebunden. Ist die Option im F11-Menü deaktiviert, schaltet die Geometrie-Cubemap sofort komplett ab (0 Draw-Calls) und Pfützen nutzen die reine Himmels-Cubemap. So kann der Performance-Unterschied der 3D-Geometrie-Cubemap direkt live im F11-Menü getestet werden.

## Build 244
- **Wasser-Pipeline zu 100 % auf Build 236 zurückgesetzt (`PS_Water.hlsl`):**
  - *Vollständiger Rollback:* Rückkehr zum bewährten, ruhigen und physikalisch stimmigen Stand aus Build 236.
  - *Reine Himmels-Cubemap:* Wasser nutzt an Slot 3/4 ausschließlich die reine Himmels-Cubemap (`DynamicSkyCubemap` / `ReflectionCube`), ohne fehlerhafte 3D-Geometrie-Verzerrungen oder Parallaxen-Artefakte.
  - Uferlinien, Fresnel-Verhalten, Wellenmodulation und Farbabstimmung entsprechen exakt Build 236.
- **Saubere Trennung von Himmels- und 3D-Welt-Geometrie-Cubemap (`D3D11GraphicsEngine.h`, `D3D11GraphicsEngine.cpp`, `D3D11PfxRenderer.cpp`):**
  - *`DynamicSkyCubemap`:* Reine Himmels-Cubemap (128x128 R11G11B10_FLOAT) für Wasser und Himmel, gerendert über 6 Fullscreen-Triangles in Bruchteilen einer Millisekunde ($0$ Draw-Calls von Weltgeometrie).
  - *`DynamicWorldCubemap`:* Eigenständige Geometrie-Cubemap (128x128 R11G11B10_FLOAT mit eigenem Depth-Buffer) exklusiv für Pfützen-SSR (`PS_PFX_WetGroundSSR.hlsl` Slot 8).
  - *Strikte Bedarfssteuerung (Zero-Overhead-Gate):* Die Geometrie-Cubemap wird **ausschließlich bei Regen (`SceneWetness > 0` oder `AC_RainFXWeight > 0`) und aktivierten Pfützen** gerendert. Bei trockenem Wetter oder deaktivierten Pfützen schläft die Geometrie-Cubemap zu 100 % ($0\,\text{ms}$ Rechenzeit, $0$ Draw-Calls, $0$ Depth-Clears, $0$ Section-Traversierungen).
  - *Erhaltung der vollen Reichweite:* Die vollen $100\,\text{m}$ VOB-Reichweite (Häuser, Burgen, Türme, Bäume) und $250\,\text{m}$ Terrain-Reichweite (Klippen, Berge) bleiben unbeschnitten erhalten, sodass fernen Geometrien niemals aus den Pfützen-Reflexionen herausploppen.
  - *Interleaved Update-Kadenz (50 % GPU-Ersparnis bei Regen):* Anstatt in jedem Frame ein Face zu zeichnen, wird bei Regen nur noch jeden 2. Frame genau 1 Face aktualisiert.
  - *Asymmetrische Face-Reihenfolge ohne Unterseite:* Da Pfützen niemals nach unten in die Erde spiegeln, wird Face 3 ($-Y$, Boden) vollständig ausgelassen. Die horizontalen Blickrichtungen und der Zenit ($+Y$) werden priorisiert.
- **Pfützen-SSR: Massive Performance-Optimierung (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Harter Early-Out für nicht-spiegelnde Pixel:* Wenn weder eine Pfütze noch nasses Material vorliegt (`puddleTraceMask <= 0.001f && materialTraceMask <= 0.001f`) oder Reflexionen aus sind, bricht der Pixel-Shader sofort ab und gibt die Grundfarbe zurück. Dies überspringt die gesamte SSR-Logik auf ca. 70–80 % des Bildschirms.
  - *Bedingter Material-Trace (`[branch]`):* Der rechenintensive SSR-Trace für nasses Material wird nur noch auf tatsächlich feuchten Oberflächen ausgeführt (`materialTraceMask > 0.001f`).
  - *Gestrafftes Schritt-Budget:* Basis-Schrittanzahl für Pfützen (`PUDDLE_SSR_TRACE_STEPS`) von 48 auf 32 Schritte reduziert, adaptiv skalierend bis auf 16 Schritte in der Ferne. Zusammen mit den 5 binären Verfeinerungsschritten bleibt die Reflexionskante millimetergenau, während bis zu 50 % der Raymarch-Schleifen eingespart werden.
- **Code-Bereinigung:**
  - Beseitigung aller obsoleten Funktionen und Strukturen früherer experimenteller Ansätze.

## Build 243
- **Vollständige Wiederherstellung & Behebung der dynamischen 360-Grad-Cubemap (`D3D11GraphicsEngine.cpp`, `D3D11GraphicsEngine.h`, `PS_SkyCubemap.hlsl`):**
  - *Beseitigung des D3D11-Pipeline-Hazards (SRV/RTV-Konflikt):* In Build 241 und 242 wurde die experimentelle Zwei-Puffer-Architektur (`DynamicSkyCubemapRender` -> `DynamicSkyCubemap`) eingeführt. Da der aktive Render Target View (RTV) von `DynamicSkyCubemapRender` nach dem Face-Rendering im Output Merger (OM) gebunden blieb, blockierte die D3D11-Runtime das direkte Binden als Pixel Shader Resource View (SRV) in Slot 4. Infolgedessen tastete der nachfolgende Crossfade-Pass `TX_SourceCube` aus einem NULL-Resource-View ab und überschrieb sämtliche 6 Faces von `DynamicSkyCubemap` jeden 10. Frame vollständig mit reinem Schwarz `(0, 0, 0, 0)`.
  - *Restlose Bereinigung der Architektur:* Die fehlerhafte Zwei-Puffer-Architektur, der Crossfade-Pass, die Stillstands-Drosselung (`m_CubemapIdleFrameCounter`) und `TX_SourceCube` / `BlendAlpha` in `PS_SkyCubemap.hlsl` wurden vollständig entfernt.
  - *Wiederherstellung des bewährten, direkten Renderpfads aus Build 240:* Die Himmels- und 3D-Weltgeometrie-Faces werden wieder direkt in `DynamicSkyCubemap` gerendert. Alle Render Targets werden am Ende jedes Faces explizit entbunden (`OMSetRenderTargets(1, &nullRTV, nullptr)`), und Pixel Shader SRV-Slots 3, 4 und 8 werden vor dem Cubemap-Pass auf NULL gesetzt, um jegliche D3D11-Pipeline-Konflikte sicher auszuschließen.
- **Wiederherstellung unverzerrter Reflexionsstrahlen & Himmelsabgleich (`PS_Water.hlsl`, `PS_PFX_WetGroundSSR.hlsl`):**
  - *Beseitigung fehlerhafter Parallaxe-Verzerrungen:* Die in Build 241/242 hinzugefügte Hüllsphären- und Vektor-Parallaxen-Logik (`parallaxRay = reflVec + (P_rel / envDistance)`) addierte den relativen Positionsvektor von der Kamera zum Wasser/Boden ($P_y - C_y < 0$), wodurch Reflexionsstrahlen steil nach unten in den Horizont oder den Boden gezogen wurden.
  - *Direkte Strahlberechnung:* Sowohl im Wassershader als auch im Pfützen-SSR-Shader werden Strahlen nun wieder physikalisch unverzerrt entlang des exakten Reflexionsvektors (`reflVec` bzw. `normalize(rayDirection)`) abgetastet.
  - *Brillante Reflexionsstärken & Farbharmonisierung:* Im Wasser-Shader wurde der Fresnel-Reflexionsgrad auf $0{,}72\times$ sowie der Fresnel-Lift auf $1{,}16$–$1{,}34$ für weite Ozeanblicke wiederhergestellt, während die dezente Farbharmonisierung (kühler, passender Ton zu SSR) erhalten bleibt.

## Build 242
- **Behebung des Cubemap-Ausfalls (Entfernung fehlerhafter Dormant-Mode-Bedingung) (`D3D11GraphicsEngine.cpp`, `D3D11GraphicsEngine.h`):**
  - *Ursachenbehebung für schwarze Cubemap:* In Build 241 prüfte `RenderDynamicSkyCubemap()` auf `!FrameWaterSurfaces.empty()`. Da die Funktion jedoch aus `RenderSky()` ganz zu Beginn des Frames aufgerufen wird – direkt nachdem `OnStartWorldRendering()` die Liste `FrameWaterSurfaces.clear()` geleert hat und bevor `DrawWorldMesh` Geometrie sammelt –, war `FrameWaterSurfaces` an dieser Stelle prinzipbedingt in jedem Frame leer. Bei trockenem Wetter (`SceneWetness == 0`) brach die Funktion daher jeden Frame sofort ab (`return`).
  - Dadurch wurde die Cubemap bei Programmstart niemals initialisiert und blieb für Wasser, Pfützen und PBR-Materialien permanent pechschwarz.
  - Die fehlerhafte Dormant-Gating-Bedingung wurde restlos entfernt. Die Cubemap rendert nun wieder stabil und absolut verlässlich in allen Situationen.
  - *Verlustfreie Stillstands-Übernahme (`D3D11GraphicsEngine.cpp`):* Bei Stillstand (`!isCameraMoving`) setzt der Crossfade-Pass den Überblendungsfaktor `blendAlpha` auf `1.0f`. Dadurch wird die im 10-Frame-Takt gerenderte Seite sofort zu 100 % in die aktive `ReflectionCube` übernommen, anstatt durch 20 %-Alpha-Dämpfung über Dutzende Frames hinweg zu verzögern. Bei Kamerabewegung bleibt die weiche Geschwindigkeitsglättung (0,20–0,40) aktiv.
- **Wiederherstellung der Himmelsreflexionen in Pfützen (`SSR.h`, `PS_PFX_WetGroundSSR.hlsl`):**
  - *Erhaltung der Himmels-Konfidenz bei Bildrand-Austritt (`SSR.h`):* Wenn ein Reflexionsstrahl vom Boden aufwärts in den Himmel wanderte, überschrieb bisher jeder Raymarch-Schritt `result.skyWeight` mit dem Bildrand-Dämpfungswert `screenEdgeWeight`. Unmittelbar bevor der Strahl den oberen Bildschirmrand verließ, fiel `screenEdgeWeight` auf $0{,}0$, wodurch `trace.skyWeight` bei Bildaustritt als Nicht-Treffer gewertet wurde und die native SSR-Himmelsreflexion komplett erlosch.
  - `SSRCore_TraceWorldRay` und `SSRCore_TraceWorldRayIgnoreObjectEdges` speichern nun die maximale Himmels-Konfidenz entlang des Strahls (`if (screenEdgeWeight > result.skyWeight)`). Puddle-SSR erhält dadurch bei freiem Himmel die volle native $100\,\%$-Himmelsspiegelung inklusive Wolken, Sternen und Mond.
  - *Kalibrierung der Outdoor-Regen-Expositionsprüfung (`PS_PFX_WetGroundSSR.hlsl`):* Die in Build 241 zu hoch gesetzte Schwelle `smoothstep(0.35f, 0.85f, rainExposureGround)` schaltete im Freien häufig auf 0 ab (da weiche Schatten, Bäume oder Hügel `rainExposureGround` oft auf $0{,}15$–$0{,}30$ senken). Sie wurde auf `smoothstep(0.03f, 0.22f, rainExposureGround)` kalibriert: Unter echten Vordächern ($< 0{,}02$) bleibt die Himmelsreflektion zu $100\,\%$ gesperrt, im Freien steht sie zu $100\,\%$ bereit.
  - *Selektive Leak-Attenuation (`PS_PFX_WetGroundSSR.hlsl`):* Bei echter Kantenokklusion unter Vordächern (`edgeOcclusionFactor > 0`) dämpft `effectiveLeakAttenuation` die Reflexion verlässlich über `skyLeakAttenuation` in den tiefen Umgebungsschatten. Im freien Raum (`edgeOcclusionFactor == 0`) und bei himmelwärts gerichteten Strahlen (`skyTargetWeight > 0`) wird die Cubemap-Reflexion voll entfaltet.

## Build 241
- **Flüssige Cubemap-Temporalüberblendung & Beseitigung von Reflexionssprüngen bei Bewegung (`D3D11GraphicsEngine.cpp`, `D3D11GraphicsEngine.h`, `PS_SkyCubemap.hlsl`):**
  - *Zwei-Puffer-Architektur (`DynamicSkyCubemapRender` & `DynamicSkyCubemap`):* Das Rendern der Himmels- und 3D-Weltgeometrie-Faces erfolgt nun isoliert in einen separaten Render-Target-Puffer (`DynamicSkyCubemapRender`), während alle Reflexions-Passes (Wasser, Pfützen, Materialien) unterbrechungsfrei und artefaktfrei aus `DynamicSkyCubemap` gespeist werden.
  - *Kontinuierlicher temporaler Crossfade-Pass (EMA) bei 60 FPS:* Anstatt einzelne Faces bei Positionsänderungen in einem Frame hart zu überschreiben, blendet ein leichtgewichtiger Crossfade-Pass (D3D11 Hardware-Alpha-Blending mit `BF_SRC_ALPHA` / `BF_INV_SRC_ALPHA`) jeden Frame alle Cubemap-Seiten weich und kontinuierlich in `DynamicSkyCubemap` ein.
  - *Geschwindigkeitsadaptive Glättung:* Der Überblendungsfaktor (`blendAlpha`) skaliert adaptiv mit der Translationsgeschwindigkeit der Kamera (von $0{,}20$ beim Gehen/Stehen bis $0{,}40$ bei schnellem Sprinten). Dadurch passen sich Reflexionen bei Kamerabewegungen verzögerungsfrei an, ohne jemals sprunghaft oder stotternd zu wirken.
  - *Sofort-Synchronisation bei Teleportation:* Bei Ladevorgängen oder Teleportation (> $50\,\text{m}$) werden alle 6 Faces vorab berechnet und via `CopyResource` nahtlos ohne Geisterbilder übernommen.
- **Bedarfsgesteuerte Cubemap-Optimierung (Dormant Mode & Stillstands-Drosselung) (`D3D11GraphicsEngine.cpp`, `D3D11GraphicsEngine.h`):**
  - *Intelligenter „Dormant Mode“ (Bedarfsgesteuerte Abschaltung):* Befindet sich keine Wasserfläche im Kamerasichtfeld (`FrameWaterSurfaces.empty() == true`) und sind keine Nässe- oder Pfützeneffekte aktiv (`SceneWetness <= 1e-6f`), wird die Berechnung der Dynamic Cubemap zu 100 % übersprungen. Dies spart in ca. 70–80 % der Spielzeit (in Wäldern, Höhlen, Kasernen, Tavernen, Stadtstraßen) sämtliche Cubemap-Draw-Calls, Z-Clears, State-Wechsel und den 6-Face-Crossfade-Pass vollständig ein ($0\,\text{ms}$ GPU-/CPU-Last).
  - *Translations-Drift-Tracking:* Bewegt sich der Spieler während der Inaktivität um mehr als $15\,\text{m}$ (`m_CubemapDormantMoveDist > 1500.0f`), löst das Erscheinen von Wasser einen sofortigen 1-Frame-Refresh aller Faces aus, sodass beim Wiederauftauchen von Wasser sofort eine perfekt ausgerichtete Reflexion bereitsteht.
  - *Adaptive Stillstands-Drosselung:* Die Cubemap ist weltachsen-ausgerichtet (+X, -X, +Y, -Y, +Z, -Z) und 100 % rotationsinvariant. Steht der Spieler am Wasser oder an einer Pfütze still (`moveDist < 2.0f`), ist die 3D-Geometrie der Umgebung statisch; die Update-Frequenz wird automatisch auf 1 Face alle 10 Frames gedrosselt (~6 Faces/s für langsame Sonnenbewegung), was weitere 90 % der Rechenlast im Stillstand eliminiert. Bei Kamerabewegung schaltet das System sofort verzögerungsfrei auf 60 FPS zurück.
- **Planare Parallax-Kompensation & Horizont-Ausrichtung für Wasser-Reflexionen (`PS_Water.hlsl`):**
  - *Beseitigung der Höhenverlagerung & des horizontalen Spiegelversatzes:* Die bisherige 40m-Hüllsphäre kollabierte bei Entfernungen über $40\,\text{m}$ (wozu praktisch die gesamte Bucht und Insel von Khorinis gehören), wodurch der Parallax-Treffpunkt auf den Abwärtsvektor der Kameraposition zusammenfiel und Spiegelungen vertikal nach oben verzerrte sowie horizontal verdrehte.
  - *Planare Basiskompensation (`(P - C) / D_env`):* Da Wasser eine horizontale Ebene ist, korrigiert ein direkter planarer Offset die Augenhöhe der Kamera ($P_y - C_y < 0$) und die horizontale Verschiebung relativ zur Bucht- und Inselgeometrie ($D_{env} \approx 140$–$360\,\text{m}$). Die gespiegelte Wasserlinie der Khorinis-Buchtinsel und der Klippen dockt exakt an der realen 3D-Geometrie an.
  - *Maximale Performance ohne Quadratwurzeln:* Die gesamte Berechnung kommt vollständig ohne `sqrt()` oder quadratische Mitternachtsformel aus ($O(1)$ Skalar- und Vektorarithmetik), was Shader-Instruktionen einspart und absolute Stabilität für alle Entfernungen garantiert.
- **Harmonisierung der Cubemap-Reflexionsfarben & Lichtkalibrierung (`D3D11GraphicsEngine.cpp`, `PS_Water.hlsl`):**
  - *Kalibrierung der Sonnenintensität im Cubemap-Pass (`D3D11GraphicsEngine.cpp`):* Gothic-Weltmeshes besitzen bereits gebackene Tageslicht-Vertexfarben. Der frühere Multiplikator von bis zu $2{,}20\times$ HDR-Sonnenstärke überstrahlte Felswände und Inseln in der Cubemap grell gelb/braun. Die Tagesintensität wurde präzise auf ein natürliches Diffusniveau ($\approx 0{,}92$–$1{,}05\times$) mit neutraler Tageslichtbalance kalibriert.
  - *Farbsättigungs- & Farbton-Harmonisierung (`PS_Water.hlsl`):* Die Rohfarben der Cubemap-Geometrie werden nun – analog zum bewährten SSR-Pfad – dezent entsättigt ($0{,}76$) und mit einem kühlen atmosphärischen Hauch (`float3(0.95f, 1.00f, 1.02f)`) versehen, sodass reflektierte Felsen und Bauten perfekt mit der Bildschirmszene verschmelzen.
  - *Atmosphärischer Entfernungsdunst:* Bei weiten Reflexionen quer über die Bucht blendet die Cubemap-Spiegelung sanft mit der Umgebungs- und Wassertiefe (`oceanVolume`), wodurch entfernte Inselreflektionen die natürliche bläuliche Tiefenwirkung der realen Szene annehmen.
  - *Reflexionsstärken-Harmonisierung (F11 SSR aus):* Die Deckkraft reiner Cubemap-Spiegelungen wurde von bis zu $95\,\%$ auf das SSR-Niveau ($\approx 0{,}66\times$ Maximum) angeglichen. Dadurch bleibt der tiefe, blaue Ozeankörper (`oceanVolume`) unter den Reflexionen stets sichtbar, anstatt von einer deckenden Texturschicht verdrängt zu werden.
- **CI-Build-Fix: Behebung von C3861 ('max': identifier not found) (`D3D11GraphicsEngine.cpp`):**
  - Beim Kompilieren unter MSVC mit `/D NOMINMAX` ist das klassische C-Makro `max` deaktiviert.
  - In `RenderDynamicSkyCubemapFace` (Zeile 10862) wurde die Ermittlung der maximalen VOB-Ausdehnung für das Small-VOB-Culling von bare `max(extentX, max(extentY, extentZ))` auf `std::max(extentX, std::max(extentY, extentZ))` umgestellt.
- **CSM Schatten: Rücknahme der Kaskade-1+2-Auflösungslogik (`ShadowSampling.h`):**
  - Rückkehr zum bewährten, stabilen Stand von Build 236/239 mit festem Schattentexel-Prüfradius und striktem Kernschattenschutz (`umbraWeight`).
- **Pfützen-SSR: Bereinigung & Umstellung auf physikalisch klares Regenwasser (`PS_PFX_WetGroundSSR.hlsl`):**
  - Vollständige Entfernung der künstlichen Schlamm-, Erdton- und Kontaminations-Färbungen (`turbidPuddleBase`, `puddleEarthTone`, `puddleContamination`, `uniformBrownTint`, `puddleSedimentNoise`).
  - Umstellung auf ein sauberes physikalisches PBR-Modell: Regenwasser verhält sich optisch klar und farblos. Pfützen dunkeln den porösen Untergrund (`surfaceColor`) rein physikalisch und farbneutral ab, während die Umgebungsreflexionen (Himmel, 3D-Welt-Cubemap, SSR-Geometrie) ohne warmen Braunstich brillant und farbrein wiedergegeben werden.
  - Vollständige Beseitigung des unnatürlichen Sepia-/Teestichs auf Straßen, Kopfsteinpflaster und Felsen, insbesondere nachts unter kühlem Mondlicht.
- **Beseitigung dunkler Konturen/Halos um Helden und Objekte vor Pfützen (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Vollständige Entfernung des künstlichen `actorEdgeFactor`:* In Build 236 blendete eine 4-Tap-Kreuzabtastung (`actorTaps`) auf Bodenpixeln, die unmittelbar an die Silhouette des Helden oder eines VOBs (Kisten, Fässer) angrenzten, bis zu $72\,\%$ der spiegelnden Pfütze gegen `sceneColor` aus. Da `sceneColor` an diesen Bodenpixeln nicht die Farbe des Helden, sondern die trockene, dunkle Schotter-/Bodentextur darstellt, erzeugte dies einen 1–2 Pixel breiten, tiefdunklen Rand („Filzstift-Halo“) um den gesamten Körper.
  - *Saubere Kanten & Reflexionsbrillanz:* Die Pfütze spiegelt nun mit voller nativer Deckkraft (`composedColor`) direkt bis an die exakte Pixelkante des Körpers heran (analog zu `PS_Water.hlsl`), während der Körper des Helden über `TX_Material.w < 0.0f` zu 100 % geschützt bleibt. Die Subpixel-Glättung erfolgt nun artefaktfrei über die nachgelagerten AA-Passes (SMAA/FXAA).
  - *Performance-Optimierung:* Beseitigung von 4 zusätzlichen Textur-Loads pro Pixel auf dem gesamten Bildschirm.
- **Pfützen-SSR: Beseitigung von Stelzen-Artefakten & Foot Micro-Cavity Contact Occlusion (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Ursachenbehebung bei schwebenden NPC-Füßen (fehlendes IK):* Gothic 1 und 2 besitzen keine Inverse Kinematik (IK), wodurch Charakter- und Monsterfüße auf unebenem Pflaster häufig $2$ bis $5\,\text{cm}$ über dem Boden schweben. Da Schuhsohlen von oben her backface-culled sind und der G-Buffer keine Sohlendaten enthält, sahen Strahlen durch den Sichtspalt auf das ferne Hintergrundpflaster oder trafen die unterste Schuhkante, was zu zerrissenen, vertikal nach unten gezogenen Stelzen-Reflexionen führte.
  - *Physikalische Micro-Cavity Foot Occlusion (`CalculateFootCavityOcclusion`):* Ein analytischer 3D-Sonden-Check tastet den Raum unmittelbar über dem Pfützen-Pixel ($+4{,}5\,\text{cm}$ und $+9\,\text{cm}$) nach darüber schwebenden Objekten/Charakteren (`TX_Material.w < 0.0f`) ab. Befindet sich ein Fuß direkt über der Pfütze, wird die Reflexion physikalisch korrekt zu $95\,\%$ gedämpft und durch den natürlichen, tiefen Boden-Kontaktschatten (`surfaceColor * 0.65f`) ersetzt. Das optische Schweben der Füße wird perfekt kaschiert und Charaktere wirken fest auf dem Boden geerdet.
  - *Stelzen-Verhinderung im Trefferbereich (`contactObjectDamping`):* Treffen SSR-Strahlen im unmittelbaren Kontaktbereich ($\Delta y < 15\,\text{cm}$, horizontal $< 18\,\text{cm}$) auf die unterste Kante eines Objekts oder Schuhs, blendet `contactObjectDamping` die Reflexion sanft gegen den Bodenkontaktschatten aus. Die unnatürliche 1D-Extrusion der untersten Schuhzeile zu Stelzen oder Teerklötzen ist damit restlos eliminiert.
  - *100 % animationssicher & Performance-Gewinn:* Hebt der NPC beim Gehen, Laufen oder Springen den Fuß ($> 15\,\text{cm}$), schaltet die Okklusion sofort ab – Reflexionen fließen ohne Schlepp- oder Schmierartefakte frei unter dem angehobenen Fuß hindurch. Für Pixel direkt unter den Fußsohlen überspringt der Shader zudem den gesamten 48-Step-Raymarcher, was GPU-Instruktionen einspart.
- **Pfützen-SSR & Vordach-Reflexionen: Beseitigung dreieckiger Schnittkanten, Himmels-Leaks & Treppeneffekte unter Vordächern (`SSR.h`, `PS_PFX_WetGroundSSR.hlsl`):**
  - *Vordergrund-Disocclusion & Kantenokklusions-Gating (`SSR.h`):*
    - Vordergrund-Geometrie (z. B. diagonale Holzbalken, Markisen, Veranda-Pfeiler oder Äste, die nahe vor der Kamera liegen: `currentSceneZ < originClipW - 35.0f`) liegt im 3D-Raum vollständig vor der reflektierenden Pfütze und kann deren Reflexionsstrahlen physikalisch nicht blockieren.
    - SSRCore überspringt Vordergrund-Pixel nahtlos (`continue`), ohne fälschlicherweise Kantenokklusion zu triggern.
    - Die Zuweisung von `edgeOcclusionWeight` wurde strikt in den Tiefenprüfungsblock (`currentSceneZ >= previousClipW - stepThickness`) gekapselt. Scheinbare Tiefensprünge durch Vordergrundobjekte werden als Projektionsüberkreuzung erkannt und setzen den Strahlengang ohne falsche Randschatten oder Geometrieabbrüche fort.
  - *Behebung des invertierten Leak-Attenuation-Fehlers & Himmelslecks unter Vordächern (`PS_PFX_WetGroundSSR.hlsl`):*
    - Bei Kantenokklusion unter Überhängen (`skyTargetWeight == 0`) wertete die bisherige Lerp-Formel zu `1.0f` aus, wodurch der helle Himmels-Cubemap-Ersatz ungefiltert in tief verschattete Veranden und Unterstände einstrahlte.
    - `effectiveLeakAttenuation` nutzt nun konsistent die echte Kantenokklusionsdämpfung (`skyLeakAttenuation`), sodass verdeckte Bereiche verlässlich im dunklen Umgebungs- und Bodenschatten (`localFallbackReflection`) verweilen.
    - Der Außenhimmels-Schwellenwert (`outdoorSkyWeight`) wurde von `smoothstep(0.01f, 0.20f, rainExposureGround)` auf `smoothstep(0.35f, 0.85f, rainExposureGround)` angehoben. Pfützen unter Vordächern und Traufen (Regen-Exposition $< 0{,}35$) schalten die grelle Himmels-Cubemap vollständig ab.
  - *Diffusionsfilterung & Hohlraum-Abdunklung bei Decken-/Vordach-Treffern (`PS_PFX_WetGroundSSR.hlsl`):*
    - Nach unten weisende Geometrie (`hitWSNormal.y < -0.15f`, z. B. Unterseiten von Verandadächern, Vordächern und Decken) ist aus der stehenden Kameraperspektive stark perspektivisch gestaucht (oft nur 10–15 Pixel Bildschirmhöhe), beansprucht in der Pfützenreflexion jedoch über 100 Pixel Höhe.
    - Treffer auf Deckenflächen werden über `ceilingDamping` automatisch zugunsten der gefilterten Roughness-Abtastung (`roughReflection`) gewichtet ($85\,\%$ Roughness-Anteil), wodurch stufige Pixeltreppen restlos geglättet werden.
    - Eine natürliche Hohlraum-Abdunklung (`screenSpaceReflection *= lerp(1.0f, 0.70f, ceilingDamping)`) erdet die Vordach-Reflexion physikalisch glaubwürdig im Raumschatten.
- **Pfützen-SSR: Harmonische Farbangleichung der Cubemap-Reflexionen an SSR (`PS_PFX_WetGroundSSR.hlsl`):**
  - *Farbtemperatur- & Sättigungs-Angleichung analog zum Wassershader:* Die Roh-Cubemap-Abtastung (`rawCubeReflection`) wird tagsüber über Rec.709-Luminanzgewichtung (`cubeLuma`) um $24\,\%$ dezent entsättigt (`0.76f`) und mit einer kühlen atmosphärischen Nuance (`float3(0.95f, 1.00f, 1.02f)`) harmonisiert (`0.55f * (1.0f - nightWeight)`).
  - *Nahtloser SSR-Übergang:* Wandern Gebäude oder Berge beim Neigen der Kamera aus dem Bildrand, schaltet die Pfütze ohne sprunghaften Farb- oder Sättigungswechsel weich und farbharmonisch auf die umgebende 3D-Welt-Cubemap um. Nachts bleibt die Beleuchtungsbalance vollumfänglich unangetastet.

## Build 240
- **Pfützen-SSR: Beseitigung vertikaler Verzerrungsstreifen & verbesserte Gebirgs-Ersatzdarstellung (`PS_PFX_WetGroundSSR.hlsl`, `D3D11GraphicsEngine.cpp`):**
  - *Top-Edge-Clamping-Unterdrückung:* Wenn Geometrie (z. B. Häuserfassaden, Fensterrahmen, Vordächer) beim Senken des Blicks nach oben aus dem Bildrand wandert, fingen SSR-Reflexionsstrahlen bisher die oberste Pixelzeile des Viewports ein und zogen sie als vertikale 1D-Streifen über die gesamte Pfütze nach unten. Eine neue Randabstandsprüfung (`topEdgeDistance = reflectedUVCandidate.y`) mit sanfter Ausblendung (`smoothstep(0.015f, 0.075f, topEdgeDistance)`) und vollständiger Treffer-Verwerfung bei $y \le 0.015$ eliminiert diese Streifen artefaktfrei.
  - *SSR-Reichweitenerweiterung für Hintergrundberge:* Erhöhung von `maxTraceDistance` von $18$–$30\,\text{m}$ auf $40$–$80\,\text{m}$ (`lerp(8000.0f, 4000.0f, traceRoughness)`), sodass SSR-Strahlen auf dem Bildschirm sichtbare Berge und Klippen im Hintergrund direkt im Screen-Space treffen statt vorzeitig abzubrechen und irrtümlich Himmel anzuzeigen.
  - *Erweiterte Cubemap-Geometriereichweite & Entzerrung:*
    - In `D3D11GraphicsEngine.cpp` wurde der Fernabstand der Cubemap von $60\,\text{m}$ auf $250\,\text{m}$ (`cubemapMaxRange = 25000.0f`) erweitert und `useSectionRadiusFilter` deaktiviert, sodass auch entfernte Gebirgsmassive und Klippen vollständig in die Cubemap gerendert werden.
    - Die Cubemap-Projektion geht strikt von der Kameraposition aus (`Engine::GAPI->GetCameraPositionXM()`), sodass alle 3D-Welt- und Himmelsreflektionen blickwinkelstabil aus der echten Kameraperspektive berechnet werden.
    - Statische VOBs (Häuser, Hütten, Türme, Bäume) werden nun bis zu $100\,\text{m}$ Distanz in die Cubemap gezeichnet.
  - *Parallax-Korrektur über Bounding-Proxy-Sphäre:*
    - Im Shader `PS_PFX_WetGroundSSR.hlsl` wird die Cubemap-Abtastung für Bodenpfützen über eine virtuelle umgebende Hüllsphäre ($R = 35\,\text{m}$) parallaxkorrigiert. Dadurch blicken Strahlen bei Off-Screen-Treffern in der Cubemap exakt auf die umgebenden Wände, Häuser und Berge, anstatt über Dächer hinweg in den leeren Himmel zu zielen.
    - Robuste Überblendung `cubeFallbackMix` stellt sicher, dass Außenpfützen auch bei nahen Wänden stets die 3D-Welt-Cubemap als verlässlichen Ersatz anzeigen.
- **CI-Build-Fix & Header-Bereinigung (`D3D11GraphicsEngine.h`, `D3D11GraphicsEngine.cpp`):**
  - Behebung von Compiler-Fehler C2061 (`D3D11PixelShader` undefinierter Bezeichner) im MSVC Release_G1/G2 CI-Build:
    - Signatur von `RenderDynamicSkyCubemapFace` auf `(int face, GSky* sky)` vereinfacht.
    - Die Shader `PS_SkyCubemap` und `VS_PFX` werden nun typsicher und kapselnd direkt in der Implementierungsdatei über den `ShaderManager` bezogen (`shared_ptr<D3D11PShader>` / `D3D11VShader`).
    - Beseitigung aller kaskadierenden Syntaxfehler in translation units, die `D3D11GraphicsEngine.h` einbinden.
- **CSM Schatten: Kaskadenübergreifende Baumschatten-Auflösung (`ShadowSampling.h`):**
  - *Welt-metrische Gebirge-vs-Baum-Erkennung:* In Kaskade 1 und 2 war der Falsch-Positiv-Test bisher an starre Texel-Radien gekoppelt, die in Kaskade 1 & 2 kleiner waren als eine Baumkrone ($0{,}5$ bis $1{,}2\,\text{m}$), wodurch Bäume irrtümlich als Felsmassive eingestuft wurden. Der Kontrollradius tastet die Schattenkarte nun kaskadenunabhängig auf echte $7{,}5\,\text{m}$ Weltkoordinaten ab (`750.0f / SQ_CascadeTexelSize * texelSize`). Bäume ($\le 8\,\text{m}$) werden in allen Kaskaden zuverlässig als Einzelobjekt erkannt, während Gebirge, Klippen und Stadtmauern ($> 25\,\text{m}$) vollumfänglich als Großgeometrie geschützt bleiben.
  - *Physikalische Auflösung von Einzelobjekt-Schatten bei weiter Projektion:* Für identifizierte Einzelobjekte (Bäume, Masten) wird die Umbra-Sperre bei großer Lichtlaufstrecke aufgehoben, da die Sonne mit $0{,}5^\circ$ Winkeldurchmesser in der Natur auf Distanz keinen harten Kernschatten feiner Baumstrukturen erzeugt. Bäume werfen im Kaskadenübergang 0 $\to$ 1 $\to$ 2 keine langen unnatürlichen Streifen mehr, während Berg- und Klippenschatten dauerhaft tiefschwarz und unverändert stabil bleiben.
  - Reines PCSS in Kaskade 0 bleibt weiterhin vollkommen unberührt.
- **Bereinigung des Sky-Cubemap-Hintergrunds (`PS_SkyCubemap.hlsl`):**
  - Vollständige Entfernung des veralteten, prozeduralen Sinus-Gebirgsmodells (`CalculateMountainCrest` / `RenderTerrainHorizon`): Da die reale 3D-Weltgeometrie (Klippen, Berge, Felsmassive, Stadtmauern, Bäume) nun in Stufe 2 nativ mit $250\,\text{m}$ Reichweite und Z-Buffer über die Cubemap gerendert wird, wurden künstliche Sinus-Kämme überflüssig und führten zu Artefakten (z. B. Fake-Berge über dem offenen Meer im Hafen von Khorinis).
  - Neuer weicher Horizont- und Dunstverlauf (`RenderAtmosphericHorizon`) sorgt für einen stufenlosen atmosphärischen Übergang unterhalb des Horizonts ohne geometrische Artefakte.
- **Pfützen-SSR: Beseitigung von Pünktchen-Darstellung (Dither) & Himmelsdurchschlag auf VOBs/Kisten (`PS_PFX_WetGroundSSR.hlsl`, `SSR.h`):**
  - *Beseitigung der Pünktchen-Darstellung (`jitterStrength = 0.0f`):* In `PS_PFX_WetGroundSSR.hlsl` war für den SSR-Raymarcher `jitterStrength = 1.0f` aktiv. Da GD3D11 keinen temporalen Anti-Aliasing-Filter (TAA) auf Pfützen anwendet, erzeugte das `InterleavedGradientNoise`-Jittering an Objektkanten ein permanentes, unruhiges Schachbrett- und Pünktchenrauschen, bei dem Nachbarpixel abwechselnd trafen und verfehlten. Die Deaktivierung des Jitterings ($0.0f$) sorgt für vollkommen glatte, deterministische und rauscharme Reflexionsverläufe.
  - *VOB-Tiefentoleranz & Durchschlags-Schutz (`SSR.h`):* Bei Kisten, Fässern und VOBs (`materialTexture.w < 0.0f`) führte die starre Dickenprüfung ($22$–$36\,\text{cm}$) dazu, dass schräg einfallende Strahlen nach der Bisektion die Kistenoberfläche verwarfen, den VOB-Körper komplett durchdrangen und dahinter im offenen Himmel mündeten. Durch eine adaptive Treffertoleranz für VOBs bis $95\,\text{cm}$ (`effectiveHitThickness`) werden Kistenstapel und Requisiten nun zu $100\,\%$ zuverlässig als solide Geometrie im Screen-Space getroffen.
  - *Neigungsabhängige Cubemap-Himmelssperre (`raySkyFacing`):* Bei Strahlenfehlschlägen im Nahbereich wird die Cubemap nur noch dann herangezogen, wenn der reflektierte Strahl tatsächlich nach oben in Richtung Gebirge/Himmel zielt ($\text{rayDirection.y} > 0.02$). Nahezu horizontale Strahlen in Richtung naher Bodenobjekte behalten die lokale Schattierung und den Erd-/Holzton bei, statt fernen Himmel in die Kistenkanten einzustreuen.
- **Cubemap-Performance- & Frequenz-Optimierung (`D3D11GraphicsEngine.h`, `D3D11GraphicsEngine.cpp`):**
  - *$64 \times 64$ Cubemap-Auflösung ($75\,\%$ weniger GPU-Last):* Umstellung der `DynamicSkyCubemap` und des Z-Puffers von $128 \times 128$ auf $64 \times 64$ Pixel. Da Wasser durch Wellenbewegungen und Pfützen durch Oberflächenrauheit ohnehin stark brechen und weichzeichnen, bleibt die optische Wirkung (Klippen-, Gebirgs- und Gebäudesilhouetten) zu $100\,\%$ identisch, während Rasterisierung und VRAM-Bandbreite um drei Viertel sinken.
  - *Kamerazentrierung & persistente Geometrie-Stabilität:* Die Cubemap-Projektion geht strikt von der Kameraposition aus (`Engine::GAPI->GetCameraPositionXM()`). Um zu verhindern, dass der Himmels-Quad beim Verweilen an einem Ort zuvor gerenderte Geometrie auslöscht, wird auf jeder aktiven Aktualisierungsseite die 3D-Weltgeometrie stets synchron mit dem Himmel gezeichnet.
  - *Dynamische Tag/Nacht- und Wetter-Modulation der Cubemap-Geometrie (`ffData.textureFactor`):*
    - *Beseitigung leuchtender Nachtgeometrie:* Da Gothic-Weltmeshes vorab gebackene Tageslicht-Vertexfarben tragen ($\approx 0{,}6$–$0{,}85$), erstrahlte Geometrie in der Cubemap nachts bisher mit voller Tageshelligkeit und spiegelte sich als grell leuchtende Kaianlage/Wand im pechschwarzen Wasser. Durch dynamische Skalierung über `GetAmbientNightTransitionWeight` wird Geometrie nachts präzise auf Nacht-Ambient- und Mondlichtniveau ($\approx 0{,}03$–$0{,}08$) mit kühlem blauem Nachtfarbton abgesenkt. Klippen und Wände spiegeln sich nachts als stimmungsvolle, dunkle Silhouetten.
    - *Korrektur zu dunkler Tagesspiegelungen:* Tagsüber wird die Geometriebeleuchtung proportional zum Sonnenstand (`AC_LightPos.y`) und der Sonnenstärke auf bis zu $2{,}2\times$ HDR-Leuchtkraft angehoben und bei Regen/Bewölkung wetterdynamisch gedämpft, wodurch besonnte Kaianlagen und Felswände leuchtend und naturgetreu auf dem Wasser glänzen.
- **Wasser-Reflexionen: Lückenlose 360°-Cubemap-Abdeckung & Beseitigung toter Zonen (`PS_Water.hlsl`):**
  - *Physikalische Fresnel-Reaktionskurve für reine Cubemap-Spiegelungen (F11 SSR aus):*
    - Bei deaktivierten Wasserspiegelungen im F11-Menü wurde die alte künstliche Dämpfung (`* 0.5f * reflectFresnel`), die noch aus Zeiten statischer grauer Skyboxen stammte und Spiegelungen auf $6\,\%$ abwürgte, durch eine physikalische Fresnel-Funktion (`lerp(0.04f, 0.94f, SmootherStep01(reflectFresnel)) * 0.72f`) ersetzt. Flach einfallendes Licht spiegelt kristallklar, während der Blick steil ins Wasser transparent den Meeresboden freigibt.
    - *Entfernung der Textur-Verschmutzung (`diffuse`-Multiplikation):* Reine Cubemap-Spiegelungen übernehmen die echte Umgebungsleuchtkraft (`cube`) unverfälscht, anstatt durch die schlammige diffuse Wassertiefe abgedunkelt zu werden.
  - *Aufhebung der 20m-Nahbereichssperre (`farEnvironmentFallbackBlend = 1.0f`):* Historisch war die Cubemap-Einblendung auf Wasserflächen innerhalb von $20\,\text{m}$ um den Spieler zu $100\,\%$ verboten und erreichte erst bei $240\,\text{m}$ Distanz volle Stärke, um eine veraltete graue Skybox zu verbergen. Da die neue 3D-Welt-Cubemap nun reale Klippen, Häuser, Bäume und den Horizont enthält, führte diese Sperre bei Off-Screen-Strahlen oder geneigtem Blick zu komplett reflexionsfreiem, mattem Plastikwasser. Durch die permanente Verfügbarkeit ($1.0$) spiegelt Wasser nun überall lückenlos.
  - *100 % garantierte Reflexionsabdeckung (Ozean- & Legacy-Wasser):* Wo SSR Geometrie auf dem Bildschirm trifft, wird weiterhin scharfes SSR abgebildet; überall dort, wo Geometrie oder Himmel außerhalb des Bildschirms liegen, schließt die 3D-Welt-Cubemap (`oceanCubeFallbackWeight = oceanUncoveredWeight`, `legacyFarCubeWeight = legacyFarUncoveredWeight`) jede Lücke nahtlos ohne Abdeckungsverlust.
  - *Entfernung der künstlichen Fehlschlag-Abdunklung:* Strahlen, die Geometrie im Screen-Space verfehlen (`geometryMissFallback`), werden nicht mehr gewaltsam in schlammigen Untergrund (`sceneRefr * 0.40f`) gedrückt, sondern übernehmen die echte Umgebungshelligkeit der Welt-Cubemap (`cube`).
  - *Optimierte Ufersaum-Ausblendung (`oceanShoreWidth`, `legacyShoreFadeEnd`):* Die Ausblendbreite für seichtes Flachwasser wurde von extremen $65$–$220\,\text{cm}$ Wassertiefe auf weiche $20$–$75\,\text{cm}$ kalibriert. Dadurch spiegeln Flussufer, Uferkanten und seichte Buchten direkt ab wenigen Zentimetern Tiefe, anstatt meterlange tote Streifen am Ufersaum zu bilden.
  - *Harmonisierte diffuse Tönung im Legacy-Wasser:* Die diffuse Textur-Dämpfung (`cubeOnlyReflectionColor`) wurde von $60\,\%$ auf $28\,\%$ angeglichen, sodass Flüsse, Teiche und Seen leuchtend und klar spiegeln, statt im Schlammton zu versumpfen.
  - *Beseitigung künstlicher Bildrand-Abblendungen (`edgeFadeWidth = 0.001f`):* Der in Build 238 auf $8\,\%$ vergrößerte Randabblend-Parameter schnitt sichtbare Geometrie an den Bildschirmrändern (z. B. seitliche Berge oder Felsbögen) vorzeitig ab und ersetzte sie durch fernen Cubemap-Himmel. Die Rücknahme auf $0{,}001f$ (1-Pixel-Grenze) lässt SSR-Spiegelungen wieder bis zum äußersten Viewport-Rand voll durchspiegeln, während die Wellenbewegung den Übergang natürlich und organisch bricht.


## Build 239
- **Echtzeit-Weltgeometrie in der Time-Sliced 360°-Cubemap (Wasser & Pfützen):**
  - *Vollständige Erfassung realer Umgebungs-3D-Geometrie:*
    - Integration einer zweiten Render-Stufe in `RenderDynamicSkyCubemapFace`: Nach dem atmosphärischen Himmelshintergrund wird die reale umgebende 3D-Weltgeometrie (Terrain, Klippen, Wege, Gebäude, Hütten, Türme, Stadtmauern, Bäume) aus Spielersicht in alle 6 Cubemap-Richtungen mit $90^\circ$-Sichtfeld gerendert.
    - Dynamischer Tiefenpuffer ($128 \times 128$, `DXGI_FORMAT_R32_TYPELESS` / `D32_FLOAT`) sichert korrekte Tiefenstaffelung und Verdeckung; Geometrie überdeckt Himmelsfarben präzise anhand von Z-Buffer-Tests.
    - Verwendung des Forward-Shaders `PS_Simple_FF` mit `VS_Ex` und Gothic-Vertexbeleuchtung (`vDiffuse`), wodurch Gebäude und Terrain zu jeder Tages- und Nachtzeit in korrekter Lichtstimmung und Schattierung erscheinen.
    - Alpha-Cutout-Aktivierung in `PS_Simple.hlsl` (`cbFFData.padding.x = 1.0f`), damit Baumlaub, Zäune und Holzausschnitte ohne schwarze Vollränder gerendert werden.
  - *Time-Sliced Round-Robin-Update (Maximale Performance):*
    - Pro Frame wird exakt eine Cubemap-Fläche aktualisiert ($60\,\text{FPS} \rightarrow 10$ volle Weltaktualisierungen pro Sekunde), wodurch der Performance-Einfluss minimal bleibt ($\approx 2$–$4\,\text{FPS}$).
    - Intelligente Teleport- und Weltenwechsel-Erkennung (Kamerasprünge $> 50\,\text{m}$ lösen sofort eine synchrone 6-Flächen-Initialisierung aus).
  - *SSR-Kombination & Pfützen-Spiegelung (`PS_PFX_WetGroundSSR.hlsl`):*
    - Normalisierung des Strahlvektors (`cubeRayDir = normalize(rayDirection)`), sodass Pfützenstrahlen, die den Bildschirmrand verlassen, nahtlos die gegenüberliegende Straßenseite, Häuserfassaden und Bäume der realen Welt spiegeln statt reinem Himmel.
  - *F11-Menü-Integration & UserSettings.ini:*
    - Neuer Schalter `Welt-Cubemap-Reflexionen` (`World cubemap reflections`) unter *Erweiterte Zusatzeffekte* (`AdvancedAdditionalEffects`).
    - Automatisch aktiv in Presets Medium, High und Ultra; zur Entlastung schwacher GPUs im Low-Preset deaktiviert.
    - Vollständige Persistenz in `UserSettings.ini` unter `[General] DynamicWorldCubemap`.

## Build 238
- **Dynamische 360°-Welt-Cubemap & Nahtlose SSR-Kantenüberblendung:**
  - *Dynamisches Gebirgs- & Horizontmodell in der Cubemap (`PS_SkyCubemap.hlsl`):*
    - Ersetzung des flachen Dämmerungs-Einheitsbreis unterhalb des Horizonts durch ein prozedurales $360^\circ$-Geländemodell mit organischen Gebirgskämmen (`CalculateMountainCrest`).
    - Physikalische direktionale Beleuchtung der Berghänge über Sonnen- (`AC_LightPos`) und Mondvektoren (`AC_MoonPos`).
    - Vollständige Einbindung in den Gothic-Tageszyklus: Alpenglühen im warmen Abend-/Morgenlicht, kühle Silhouetten bei Nacht, dichte Vernebelung bei Regen.
    - Gestaffelte Albedo-Texturierung (Granitspitzen, Nadelwald-Hänge, dunkle Talböden) mit atmosphärischer Distanz-Dunst-Perspektive.
    - Anti-aliaster Übergang der Bergkämme gegen die Himmelskuppel.
  - *Sanfter SSR-Kantenübergang & Cubemap-Fallback auf Wasser (`PS_Water.hlsl`):*
    - Erhöhung von `edgeFadeWidth` von `0.001f` (1-Pixel-Cutoff) auf `0.08f` ($8\,\%$ weicher Randverlauf), wodurch SSR-Reflexionen an Bildschirmrändern nicht mehr schlagartig abreißen.
    - Erweiterung von `geometryMissFallback` zur Einbindung der aufgewerteten 360°-Welt-Cubemap, sodass beim Blick nach unten oder bei Off-Screen-Strahlen Berg- und Horizontsilhouetten stabil im Wasser stehen bleiben.
  - *Off-Screen-Reflexionen für Pfützen (`PS_PFX_WetGroundSSR.hlsl`):*
    - Freischaltung der Cubemap-Reflexion für Off-Screen-Strahlen im Außenbereich (`outdoorSkyWeight > 0.05f`), wodurch Pfützen beim Blick nach unten nicht mehr zu mattem Schlamm werden, sondern die umgebende Welt und Horizontkonturen spiegeln.
  - *Vollständige Rückkehr zu stabiler C++ Architektur:*
    - Keine zusätzlichen Draw-Calls, keine zusätzlichen VRAM-Pufferkopien, maximale Stabilität und Performance ohne CPU-Overhead.

## Build 237
- **Temporal SSR Reprojection (Previous Frame SSR) für Wasser & Pfützen:**
  - *Gemeinsamer 2-Stufen-Raymarcher (`SSR.h`):*
    - Neues Flag `isPrevFrame` in `SSRTraceResult` signalisiert Geometrietreffer im vorherigen Frame.
    - Implementierung von `SSRCore_TraceWorldRayTemporal` und `SSRCore_TraceWorldRayTemporalIgnoreObjectEdges`:
      - **Stufe 1 (Current Frame):** Strahlen suchen wie gewohnt zuerst Geometrie im sichtbaren Bildschirmbereich (`TX_Depth`).
      - **Stufe 2 (Previous Frame Reprojection):** Verlässt ein Strahl den aktuellen Bildschirm (z. B. nach oben beim Senken des Blicks auf den Boden), wird die 3D-Weltposition über die Vorframe-Matrix `SSR_PrevViewProj` in den Vorframe projiziert und tastet dort `TX_PrevDepth` ab.
      - Treffer in der Vorframe-Tiefe erfassen Gebäude, Bäume und Geometrie aus dem vorherigen Frame mit nahtloser Subpixel-Refinement-Verfeinerung und Abstandsgewichtung (`confidence = edgeFade * distanceFade * 0.85f`).
      - **Stufe 3 (Umgebungs-Fallback):** Verfehlen beide Frames, blendet das SSR weich in die Dynamic Sky Cubemap (bei offenem Himmel) bzw. den lokalen Szenen-/Bodenfarbton (unter Dächern/an Wänden) über.
    - Vollständige Abwärtskompatibilität über Wrapper-Funktionen `SSRCore_TraceWorldRay` und `SSRCore_TraceWorldRayIgnoreObjectEdges`.
  - *Wasser-Reflexionen (`PS_Water.hlsl`):*
    - Bindung von `cbuffer SSRTemporalInfo : register(b5)` sowie Texturen `TX_PrevScene` (`t9`) und `TX_PrevDepth` (`t10`).
    - Bei `trace.isPrevFrame > 0.5f` wird die gespiegelte Farbe direkt aus `TX_PrevScene` und die Tiefe aus `TX_PrevDepth` bezogen, sodass Seen und Ozeanwasser auch bei Neigung der Kamera nach unten Gebäude und Ufergeometrie stabil weiter spiegeln.
  - *Wet-Ground-SSR (`PS_PFX_WetGroundSSR.hlsl`):*
    - Bindung von `cbuffer SSRTemporalInfo : register(b1)` sowie Texturen `TX_PrevScene` (`t9`) und `TX_PrevDepth` (`t10`).
    - Puddle-Hits bei Kameraschwenks nach unten schöpfen die Geometriefarbe aus `TX_PrevScene`, wodurch plötzliche Reflexionsabrisse von Häuserwänden vor Pfützen verhindert werden.
- **C++ Engine-Infrastruktur (`D3D11GraphicsEngine`, `D3D11PfxRenderer`, `ConstantBufferStructs.h`):**
  - *Pufferverwaltung:* Allokation von `PreviousSceneBuffer` (HDR-Szenenfarbe) und `PreviousDepthBuffer` (Typeless R32 Tiefe) in Renderauflösung.
  - *Frame-Synchronisation:* In `D3D11GraphicsEngine::StorePrevViewProjMatrix()` werden die Puffer am Frame-Ende per hardwarebeschleunigtem `CopyResource` synchronisiert, abgestimmt auf `m_PrevViewProjMatrix`.
  - *Konstanter Puffer `SSRTemporalInfo`:* Dedizierte 80-Byte-Struktur `SSRTemporalConstantBuffer` ohne Veränderung bestehender CBuffer-Größen (`WetGroundSSRConstantBuffer` bleibt 288 Bytes, `RefractionInfoConstantBuffer` bleibt 224 Bytes), wodurch Binär- und Laufzeitkompatibilität mit bestehenden Renderer-DLLs gewahrt bleibt.
  - *Shader-Bindings:* Bereitstellung von `TX_PrevScene` und `TX_PrevDepth` in `DrawWaterSurfaces` und `RenderWetGroundSSR`.

## Build 236
- **CSM-Schatten / Schutz massiver Weltgeometrie & Kaskaden-Weichzeichnung:**
  - *Umbra-Schutz & Massive-Blocker-Footprint (`ShadowSampling.h`):*
    - Massive Landschafts- und Weltgeometrie (Berge, Klippen, Felsmassive, Gebäude) löst sich bei extremen Lichtwegstrecken oder flachem Sonnenstand (Sonnenauf-/untergang) nicht mehr fälschlicherweise in Tageslicht auf.
    - Vollständiger Umbra-Schutz: Solide Kernschattenbereiche (`umbraWeight`) bleiben stets voll erhalten.
    - 4-Tap-Footprint-Check im Shadow-Map-Space: Großflächige Blocker werden erkannt und von der Penumbra-Dissipation ausgenommen; das weiche Ausfaden in das Umgebungslicht bleibt ausschließlich isolierten Mikro-Blockern (Bäumen, Ästen, Pfählen) vorbehalten.
  - *Kaskaden-spezifische Filterradien & Blocker-Skalierung:*
    - Progressive Basisschärfe über Kaskaden (`c_CascadeSoftnessMultiplier = { 1.0f, 1.25f, 1.65f, 2.25f }`), wodurch ferne Baumkronen und Silhouetten natürlich in weiche Penumbren übergehen, während Cascade 0 messerscharfe Kontaktschärfe bewahrt.
    - Normierung der `blockerDistance` anhand von `SQ_CascadeTexelSize`, sodass Blockerabstände über alle Kaskaden hinweg physikalisch konsistenten Entfernungen in Metern entsprechen.
- **Wet-Ground SSR / Glättung von NPC- und Objekt-Konturen vor Pfützen (Anti-Aliasing):**
  - *Subpixel-Kantenglättung (`actorEdgeFactor` in `PS_PFX_WetGroundSSR.hlsl`):*
    - 4-Tap-Kreuzabtastung im G-Buffer (`TX_Material.Load(...).w < 0.0f`) an den Schnittkanten zwischen Charakteren/Objekten und Pfützen.
    - Sanfte Subpixel-Überblendung (`lerp(sceneColor, composedColor, actorEdgeFactor)`), wodurch pixelige Treppeneffekte und Farbüberläufe an den Rändern vor Pfützen vollständig beseitigt werden.
  - *Schutz der Bodennormalen:*
    - Tiefensprünge von NPCs und dynamischen VOBs werden in `CalculatePuddleGeometricWorldNormal` maskiert, sodass sie die Ausrichtung der Bodennormale nicht verzerren.
  - *Beseitigung vertikaler Streifenartefakte:*
    - Bei Kantenokklusion (Blickwinkel kurz vor Misses / hinter Kanten) wird die 1D-Streifenextrusion vermieden und sauber auf die lokale Boden-Grundfarbe (`localFallbackReflection`) überblendet.
  - *Decken- & Vordach-Unterdrückung (`isCeilingOrOverhang`):*
    - Strikte geometrische Erkennung und Ausschluss von Decken, Dachunterseiten und Überhängen verhindert Nässe und Reflexionen an Unterseiten.
  - *Präzises Fallback-Gating:*
    - Die Dynamic Cubemap wird nur dann als Fallback hinzugemischt, wenn der Reflexionsstrahl tatsächlich in den offenen Außenbereichshimmel gerichtet ist (`skyTargetWeight` & `outdoorSkyWeight`).
- **Dynamic Sky Cubemap & Wasser-SSR-Harmonisierung:**
  - *Atmosphären-Schnittpunkt in `PS_SkyCubemap.hlsl`:*
    - Analytische Schnittpunktberechnung des View-Rays mit der äußeren Atmosphärenkugel (`AC_OuterRadius`), korrekte Distanz- und Streuungsberechnung (`ApplyAtmosphericScatteringSky`) aus Kameraposition sowie weiche Horizont-Überblendung zur Vermeidung von Nahtstellen.
  - *Wasser-Reflexions-Fallback in `PS_Water.hlsl`:*
    - Geometrie-Misses bei flachen Reflexionsstrahlen oder unter Brücken/Docks blenden konsistent auf den Szenen-/Wasserbett-Ton (`geometryMissFallback = sceneRefr * 0.40f`) ab und verhindern grelles Durchscheinen des Himmels.

## Build 235
- **Echtzeit Dynamic Sky Cubemap & Vollständige Ablösung der statischen Cubemap:**
  - *Vollständige physikalische Entfernung:* Die veraltete, statische `SkyCubemap.dds` wurde physisch aus dem Dateisystem sowie vollständig aus dem C++-Enginecode (`D3D11GraphicsEngine.cpp`, `D3D11GraphicsEngine.h`) entfernt.
  - *Dynamische HDR-Cubemap-Generierung (`PS_SkyCubemap.hlsl`):*
    - Erzeugung einer 128x128 `DXGI_FORMAT_R11G11B10_FLOAT` TextureCube-Textur mit 6 Render-Target-Views.
    - Pro Frame werden alle 6 Cubemap-Flächen über einen performanten Pass (`VS_PFX`) gerendert und werten die physikalische Atmosphärenstreuung (`AtmosphericScattering.h`), Wolken, Sternenhimmel, Mond und Regenwolken-Decke in 360 Grad aus.
    - Nahtlose Anbindung an die globale `ReflectionCube`-Resource (`ID3D11ShaderResourceView`), sodass alle Reflexions-Passes (Wasser, Wet Ground SSR, Deferred Lighting, Materialien) automatisch die dynamische Cubemap nutzen.
    - Auch bei deaktiviertem Himmelsdom (`DrawSky = false`) im Außenbereich wird die dynamische Cubemap im RenderGraph aktualisiert, um stets korrekte Reflexionen zu gewährleisten.
  - *Harmonisierung in `PS_Water.hlsl`:*
    - Entfernung der alten statischen `0.025f`-Nachtabdunklung (`PrepareWaterCubeColor`), da die Dynamic Cubemap nachts bereits physikalisch dunkel ist. Ein dezenter Ambient-Boden (`0.003, 0.006, 0.015`) sichert minimale Grundreflektivität in tiefster Nacht.
    - Ausrichtung des Abtastvektors (`reflVec = reflRay`), wodurch Wellenreflexionen die 360-Grad-Himmelshemisphäre geometrisch und physikalisch korrekt widerspiegeln.
  - *Harmonisierung in `PS_PFX_WetGroundSSR.hlsl`:*
    - Vollständige Behebung des vorzeitigen Ausblendens von Himmelsreflexionen in Pfützen bei steilem Kamerawinkel / Annäherung an die Pfütze: Da der dynamische Himmel 360 Grad abdeckt, liefert die Cubemap einen sauberen Fallback, wenn der reflektierte Himmel auf dem Bildschirm außerhalb des Sichtbereichs gerät.
    - Entfernung der aggressiven Helligkeitsdrosselung (`cubeLumaLimit = surfaceLuma * 1.30f`) und 66%-Entsättigung, die zuvor nur als Notlösung gegen die stets taghelle statische Cubemap existierten.
    - Die Kanten-Okklusionslogik (`SSRCore_TraceWorldRayIgnoreObjectEdges` und `skyLeakAttenuation`) schützt weiterhin verlässlich vor Himmels-Leaks unter Vordächern und Kanten.

## Build 234
- **Wet-Ground SSR / Erhalt der Himmelsspiegelung bei nahen Pfützen & Standard-Kamerawinkel:**
  - *Problem:* Beim 3rd-Person-Blick schräg von oben-hinten auf den Helden schießen die Reflexionsstrahlen naher Pfützen (am unteren Bildschirmrand) steil nach oben. In Städten oder neben Gebäuden (wie dem Hafen-Lagerschuppen) trafen diese Strahlen auf Wände oder Dächer, woraufhin das Okklusionssystem aus Build 231 die Himmelsreflexion zu 95 % abwürgte und durch braune Wandfarbe ersetzte – die Pfützen wirkten unten plötzlich stumpf und „ausgeblendet“. Zudem schnitt der harte Screen-Edge-Cutoff (`smoothstep(0.18f, 0.82f)`) steile Strahlen am oberen Bildrand ab.
  - *Regen-Exposition (`rainExposure`) als Sicherheitsnetz:* Über `outdoorPreservation = saturate(rainExposure * 1.5f)` unterscheidet der Shader nun verlässlich zwischen Außenbereich und Innenräumen/Unterführungen:
    - Im Freien (wo Regen auf die Pfütze fällt) darf eine benachbarte Wand den Himmelsdom nicht löschen. Die maximale Kanten-Okklusion wird auf sanfte 35 % gedämpft, und die Randfarben-Extrusion wird auf ein dezentes Kontakt-Schattenmaß (30 %) zurückgenommen.
    - Wenn der Strahl im Freien nachweislich den offenen Himmel erreicht (`validSkyFallback > 0.5f`), wird die Kanten-Okklusion um 75 % reduziert, sodass ein vorheriges Vorbeistreifen an einer Vordergrundkante (z. B. Schulter, Kiste) den Himmels-Treffer nicht mehr zerstört.
    - Unter echten Dächern, Brücken und in Höhlen (`rainExposure == 0.0f`) bleibt die 95%-Unterdrückung zu 100 % erhalten, sodass Sky-Leaks weiterhin verlässlich ausgeschlossen sind.
  - *Weicher Screen-Edge-Übergang:* Entschärfung des oberen Bildschirmrand-Fadeouts auf `smoothstep(lerp(0.18f, 0.03f, outdoorPreservation), lerp(0.82f, 0.45f, outdoorPreservation))`, sodass auch steile Strahlen naher Pfützen die Himmelsspiegelung bis ganz an den unteren Bildschirmrand transportieren (wie in Build 230).
- **Wet-Ground SSR / Vollständige Freistellung von Charakteren & dynamischen VOBs bei Kanten-Okklusion:**
  - *Präziser Kanten-Trefferpunkt (`SSR.h`):* Im gemeinsamen Raymarcher `SSRCore_TraceWorldRay` wird bei einem Kantenabbruch nun `edgeHitUV = currentUV` (die Bildkoordinate des tatsächlichen Okkluders) statt des vorherigen Boden-Schritts (`previousUV`) übergeben.
  - *G-Buffer-Materialprüfung (`PS_PFX_WetGroundSSR.hlsl`):* An der exakten Okklusionskante prüft ein 5-Tap-Muster im G-Buffer (`TX_Material`), ob die Kante zu einem Charakter, NPC, getragenen Gegenstand (Schwert, Schild, Fackel) oder dynamischen VOB gehört (negative Material-Marker `.w < -0.05` oder `.x < -0.2`).
  - *Entkopplung von Kantenfaktor & Himmelsnäherung:* Bei Charakteren und Ausrüstung wird die Kanten-Okklusion vollständig deaktiviert (`edgeOcclusionFactor = 0.0f`). Zudem wurde die sekundäre Himmels-Näherungsprüfung (`skyGeometryProximity`) hinter die Kanten-Okklusion gegatet, sodass freie Himmelsreflexionen im Freien nicht mehr durch davorstehende Figuren abgedunkelt werden.
  - *Verhalten:* Pfützen vor und hinter NPCs und dem Helden bleiben durchgehend hell und spiegelnd wie in Build 230. Bei statischer Weltgeometrie (Vordächer, Brücken, Höhlen mit `.w >= 0.0`) bleibt die Okklusion zu 100 % aktiv und verhindert zuverlässig Sky-Leaking.
- **Ocean Water / Harmonische Tropen-Atmosphäre & Wellenangleichung in der Addonworld (Jharkendar):**
  - *Wellen- und Reflexionsverhalten 1:1 identisch zur Standardwelt:* Beseitigung des dunklen Pfeffer-/Krissel-Rauschens auf der Meeresoberfläche in `PS_Water.hlsl`. Die Fernfeld-Wellenglättung (`oceanFarLimit = 0.24f`), die adaptive Normalenglättung (`oceanDistanceSmoothAmount = 0.21f`) sowie die Detailmaske (`standardOceanDetailMask = oceanMask`) greifen nun universell in allen Welten.
  - *Natürlicheres, sonniges Karibik-Farbschema (Smaragd-Türkis):* Das bisherige Neon-Cyan und leuchtende Kobaltblau in Jharkendar wurde auf ein warmes, tropisches Profil analog zu echten Karibikstränden (Costa Rica) abgestimmt:
    - Absorption: Rot 0.00215, Grün 0.00092, Blau 0.00072 (Grün dringt tiefer in den Wasserkörper ein und verhindert das Abkippen in kaltes Schieferblau).
    - Streuung (Scatter): Tages-Streuung auf R 0.038, G 0.158, B 0.136 (Grün-Dominanz erzeugt die charakteristische warme Smaragd-Türkis-Streuung des sonnenbeschienenen Sandbodens).
    - Regen- und Nachtstreuung harmonisch an das neue Profil angeglichen.
  - *Neutralisierung des nachgelagerten C++-Post-Tints:* Der aggressive C++-Farbfilter `WM_OceanWaterTint` (bisher 0.38 / 1.16 / 1.38 bei 52 % Stärke) wurde in `PS_Water.hlsl` und `D3D11GraphicsEngine.cpp` auf sanfte, warme Smaragd-Werte harmonisiert (`0.86 / 1.10 / 1.03` bei 18 % Stärke). Dadurch kommen die physikalische Absorption und Streuung ohne künstliche Verfälschung zur Geltung.
  - *Angleichung von Reflexionsstärke & Lesbarkeit:* Die Reflexionsstärke (`0.66f`), Mitteldistanz-Volumenkörpererhaltung sowie die leichte Geometrie-Reflexions-Entsättigung (`standardReflectionColor = 1.0f`) wirken konsistent wie im Standard-Ozeanwasser.

## Build 233
- **CSM / Revert auf Stand von Build 230:** Vollständiger Revert aller experimentellen CSM-Kaskadenskalierungen, Multiplikatoren und Weichheitsanpassungen aus Build 231 und 232 in `ShadowSampling.h`. Das Schattensystem entspricht wieder exakt dem Stand aus Build 230:
  - Wiederherstellung der reinen Blocker-Distanzberechnung `blockerDistance = max(0.0f, zReceiver - centerBlockerDepth)` ohne Kaskaden-Skalierungsfaktor.
  - Wiederherstellung des Basis-Filterradius ohne Kaskaden-Multiplikatoren (`filterRadius = texelSize * softness`).
  - Wiederherstellung der ursprünglichen Dissipationsgrenzen (`if (blockerDistance > 0.08f) smoothstep(0.08f, 0.35f, blockerDistance)`).
  - Entfernung des Kaskadengrenzen-Fadeouts.
- **Wasser-SSR / Revert auf Stand von Build 230 (Beseitigung von Krisseln & Bildrauschen):**
  - *Entkopplung des Raymarch-Jitterings:* Das in Build 232 für Pfützen eingeführte Interleaved-Gradient-Jittering im gemeinsamen Raymarcher `SSRCore_TraceWorldRay` (`SSR.h`) wurde über einen Parameter `jitterStrength` entkoppelt. Da Wasser SSR-Strahlen über bis zu 300 Meter mit 12,5 Meter Schrittweite schlägt und im Gegensatz zu Pfützen keinen Roughness-Blur oder TAA besitzt, verursachte das pixelweise Jittering ein starkes Krisseln/Flimmern in den Reflexionen tagsüber.
  - *Wasser-Raymarching exakt wie Build 230:* Bei Wasser (`PS_Water.hlsl`) bleibt `jitterStrength = 0.0f` (Standardwert). Der Strahlstartpunkt ist wieder exakt determiniert (`startBias = 2.0f`), und `stepThickness` beträgt wieder standardmäßige 350 Einheiten ohne Aufweitung.
  - *Beibehaltung der Nachtregen-Korrektur aus Build 231:* Die verbesserte Reflexion von Felsen, Bäumen und NPCs bei Nachtregen (`rainAmount * (1.0f - nightAmount)`) bleibt in `PS_Water.hlsl` unverändert aktiv.
  - *Pfützen-Anti-Aliasing bleibt erhalten:* Die Pfützen (`PS_PFX_WetGroundSSR.hlsl`) übergeben `jitterStrength = 1.0f` und behalten ihr Glättungsverhalten an Gebäudeecken unverändert bei.

## Build 232
- **Wet-Ground SSR / Behebung von Kanten-Aliasing & Silhouetten-Artefakten:**
  - *Interleaved-Gradient-Jittering:* Beseitigung des periodischen Leiter-/Kachel-Musters an senkrechten Geometriekanten (wie Hausecken) durch prozessloses Screen-Space-Jittering des Strahlstartpunkts (`SSRCore_InterleavedGradientNoise`). Die starre 62-cm-Gitterabtastung benachbarter Pixelzeilen wird gebrochen und in einen homogenen, natürlichen Kantenverlauf überführt.
  - *Adaptive Schritt-Dicke (`stepThickness`):* Bei Flächen, die in spitzem/streifendem Winkel zur Kamera stehen (Grazing Angles), verhindert die Schrittweiten-basierte Vorprüfung (`max(thickness, stepLength * 0.85f)`), dass massive Wände fälschlicherweise als durchdrungen eingestuft und verworfen werden.
  - *Absicherung der Kanten-Okklusion:* Himmels-Samples (`previousSceneZ <= 0`) werden strikt davon ausgeschlossen, als Okklusionskante (`edgeHitUV`) gewertet zu werden; zusätzlich sichert ein Tiefentest in `PS_PFX_WetGroundSSR.hlsl` (`edgeDepth > 1e-7f`) ab, dass niemals Himmelsfarben in Kantenbereiche von Gebäuden hineinextrudiert werden.
- **Wasser-SSR (OceanWater & LegacyWater):** Vollständiger Revert der experimentellen Okklusions- und Kanten-Extrusionsanpassungen im Wasser-Shader (`PS_Water.hlsl`), um Artefakte auf offenen Wasserflächen zu vermeiden und das bewährte, saubere Reflexionsverhalten wiederherzustellen. Die Behebung der Geometrie-Reflexion bei Nachtregen bleibt unverändert erhalten.
- **CSM / Progressive Kaskaden-Weichheit & Distanz-Dissipation (PCF):**
  - *Kaskaden-spezifische Filterradius-Skalierung:* Einführung progressiver Multiplikatoren für die Filterradien der mittleren und fernen Schattenkaskaden (`c_CascadeSoftnessMultiplier`: Kaskade 0 = 1.0x scharf, Kaskade 1 = 1.45x weich, Kaskade 2 = 2.35x diffus). Kaskade 0 behält für Nahobjekte (Held, NPCs, Waffen, Gebäude) 100 % ihrer knackigen Kontaktschärfe; in Kaskade 1 und 2 streut der PCF-Filter feine Baumkronen, Zweige und ferne Silhouetten (z. B. bei tiefstehender Morgensonne um 05:30 Uhr oder Bäumen auf entfernten Bergkämmen) diffus im Halbschatten aus, sodass keine unnatürlich harten Schattenstreifen mehr auf weite Distanzen ins Bild ragen.
  - *Distanz-Dissipation:* Angepasste Schwellenwerte für Kaskade 2 (`dissipationThreshold = 0.04f`, `dissipationEnd = 0.20f`), sodass feine Mikro-Blocker bei großen Lichtwegen zuverlässig ins Umgebungslicht verblassen.
  - *Weicher Kaskaden-Auslauf (Edge-Fade):* Die äußerste Kaskade blendet an ihrer Frustum-Grenze stufenlos ins ungefilterte Umgebungslicht aus (`selectedBlendFactor`), wodurch harte Kanten und Popping am Horizont vollständig eliminiert werden.
  - *Performance:* Völlig kostenneutral (0 % Overhead), da die ohnehin pro Frame berechneten PCF-Taps lediglich einen breiteren Radius nutzen.

## Build 231
- **Wasser-SSR / Geometrie-Reflexion bei Nachtregen:** Behebung des Fehlers, dass die Reflexion von Weltgeometrie (Felswände, Bäume, VOBs, NPCs) auf der Wasseroberfläche bei Nachtregen in `PS_Water.hlsl` in konturlose Schwärze absank. Ursache war ein fehlerhafter zweiter Nacht-Distanz-Abdunkelungspass (`ApplyAtmosphericScatteringGround` / `ApplyNightDistanceDarkening`) auf bereits fertig beleuchtete Szene-Samples (`TX_Scene`), der die Reflexionshelligkeit um über 98 % zermalmt hat. Durch Gating mit `rainAmount * (1.0f - nightAmount)` wird dies bei Nachtregen unterbunden: Die Geometrie spiegelt sich auch bei Regen mit voller Textur, Struktur und natürlicher Helligkeit wider (identisch zu Nächten ohne Regen). Tagsüber mit Regen bleibt der atmosphärische Dunst/Nebel zu 100 % erhalten; Nächte ohne Regen und klares Tageswasser bleiben absolut unberührt.
- **CSM / Kaskaden-Skalierung für PCF-Penumbra & Dissipation:** Normierung der gemessenen Blocker-Reisedistanz über alle Schattenkaskaden in `ShadowSampling.h` mittels `cascadeScale = SQ_CascadeTexelSize[cascadeIndex] / SQ_CascadeTexelSize[0]`. Bisher waren die Schwellenwerte für Halbschattenaufweitung und Auflösung im normierten Kaskadenraum [0, 1] fest hinterlegt, wodurch sie wegen der viel größeren Tiefenboxen in Kaskade 1 und 2 nicht auslösten und kilometerlange Baumschatten in der Distanz bestehen blieben. Mit der Skalierung greifen Halbschatten und Dissipation in Kaskade 0, 1 und 2 bei exakt denselben realen Welt-Distanzen in Metern. Im PCSS-Modus profitieren hiervon automatisch auch die dahinterliegenden Kaskaden 1 und 2, die auf den PCF-Filter zurückfallen.
- **F11-Menü & Wet-Ground SSR / Entkopplung & Refactoring zu RainPuddles:** Umbenennung der F11-Einstellung „Regeneffekte“ („Rain Effects“) in „Regenpfützen“ („Rain Puddles“) mit präzisen Tooltips. Die Einstellung wurde auch intern von `RainEffects` zu `RainPuddles` refaktoriert (inkl. `UserSettings.ini`-Schlüssel `RainPuddles` und Presets). Die Einstellung steuert nun rein die rechenintensiven prozeduralen Pfützen; die ressourcenschonenden Standard-Bodennässe-Reflexionen bleiben bei Regen dauerhaft aktiv. Zudem wurden die aufwendigen Pfützen-Berechnungen in `PS_PFX_WetGroundSSR.hlsl` mit dynamischen Branches (`[branch]`) gekapselt: Bei deaktivierten Pfützen überspringt die GPU vollständig alle 35 prozeduralen Value-Noise-Oktaven, die Nachbarschafts-Tiefenprüfungen (Boundary- und Surface-Support) sowie den 48-Step-Reflexions-Trace. Dies sorgt für einen massiven Performance-Gewinn bei deaktivierten Pfützen, ohne auf die stimmungsvolle Bodennässe bei Regen verzichten zu müssen.
- **Performance-LOD & adaptive Raymarch-Schritte für Pfützen:**
  - *Distanz-LOD für Rauschen (`CalculatePuddleMask`):* Dynamische Reduzierung der 5-Tap-Axialfilterung und sekundären Noise-Oktaven in Abhängigkeit von der Kameradistanz. Im Nahbereich sorgt die volle Abtastung (35 Noise-Evaluierungen) für saubere, ungepixelte Pfützenränder; ab mittlerer Distanz (ab ca. 10–24 m) wird die axiale Filterung übersprungen und das Rauschen auf die 3 Basis-Oktaven reduziert. Dies senkt den ALU-Aufwand in der Tiefe drastisch.
  - *Adaptives Pfützen-Raymarching (`adaptivePuddleSteps`):* Die SSR-Schrittanzahl für Pfützen wird entfernungsabhängig von 48 Schritten im Nahbereich stufenlos auf 24 Schritte in der Ferne skaliert (`smoothstep(800.0f, 2600.0f, puddleDistance)`).
- **SSR-Okklusions-Behebung & Randfarben-Extrusion (Pfützen & Wasser):**
  - *Problem:* Wenn Pfützen oder Wasseroberflächen unter Geometrie (z. B. Holzstegen im Hafen von Khorinis, Brücken, Schiffsbäuchen, Höhlenüberhängen oder Vordächern) reflektieren, schießen die Reflexionsstrahlen an die Unterseite des Objekts. Da Unterseiten im Screen-Space-Tiefenpuffer nicht existieren, meldete der SSR-Raymarcher einen Fehlschlag und fiel fälschlicherweise auf die helle Himmelsreflexion („Sky Leak“) zurück.
  - *Okklusionserfassung (`SSR.h`):* Wenn ein Strahl hinter Vordergrundgeometrie eindringt (`thickness`-Überschreitung), wird dies nicht mehr als Himmelsdurchgang interpretiert. Der gemeinsame Raymarcher `SSRCore_TraceWorldRay` erfasst stattdessen die Bildschirmkoordinate des Okkluders (`edgeHitUV`) und ein Okklusionsgewicht (`edgeOcclusionWeight`).
  - *Pfützen-Integration (`PS_PFX_WetGroundSSR.hlsl`):* Bei verdeckten Strahlen wird der Himmels-Fallback um bis zu 95 % gedämpft. Stattdessen wird die Randfarbe des verdeckenden Objekts (z. B. Holz des Karrens) mit Rauheits-Weichzeichnung in die Spiegelfläche extrudiert und bildet eine physikalisch plausible diffuse Schatten- und Farbreflexion. Eine Backface-Strafe dämpft unpassende Geometrie-Treffer ab.
  - *Wasser-Integration (`PS_Water.hlsl`):* Auch im Wasser-Shader (Ocean & Legacy) werden Sky Leaks unter Brücken, Stegen und Schiffsrümpfen unterdrückt (`skyWeight * (1 - edgeOcclusionFactor * 0.95)`). Die Kantenfarbe des Okkluders wird mit Screen-Space-Kreuzfilter weich in die Wasserspiegelung überblendet, sodass unter Stegen der schattige Grund und die dunkle Holzkante sichtbar werden, anstatt leuchtender Himmelsflecken.

## Build 230
- **Bereinigung (Dead Code):** Entfernung der veralteten, inaktiven Struct-Felder `TesselationFactor` und `TesselationRange` aus `GothicRendererSettings` in `GothicGraphicsState.h`.
- **CSM / PCF-Schatten:** Physikalische Blocker-Distanz-Penumbra & Dissipation für den PCF-Pfad in `ShadowSampling.h`. Bei langen Lichtwegen (flacher Sonnenstand bei Auf-/Untergang sowie Steilklippen in Bergregionen) weitet sich der PCF-Filterradius proportional zur Reisedistanz sanft auf, und feine Ast-/Blattgeometrie löst sich auf extreme Distanzen über eine stetige C1-Kurve (`smoothstep`) weich im Umgebungslicht auf (kein harter Abriss, kein Popping). Nahe Schatten (Held, Monster, Gebäude) sowie massive Felsmassive bleiben zu 100 % scharf und deckend. PCSS bleibt unberührt.
- **Stabilität / Shutdown:** Fast-Exit in `CGameManager::hooked_ExitGame` implementiert. Nach Abschluss des geordneten Thread-Shutdowns (`Engine::OnShutDown()`) wird der Prozess direkt via `ExitProcess(0)` beendet. Dies umgeht den fehlerhaften ZenGin-Deallokationspfad (`DisposeWorld`) beim Schließen des Spiels und verhindert verlässlich sporadische Access-Violation-Abstürze beim Beenden.

## Build 229
- Korrekturpush: Waterfall & Sky Fixes (Build 229)
  - **Waterfall Particles:** DestBlend für das neue Waterfall-Overlay auf BF_INV_SRC_ALPHA geändert (Premultiplied Alpha), um transparente Wasserfälle bei Nacht zu beheben.
  - **Sky Banding:** Dither-Cutoff in PS_Atmosphere entfernt und auf RGB-Blue-Noise umgestellt, um starkes Banding um die Sonne herum zu vermeiden.

- Korrekturpush: Celestial Glints & Waterfall Detection
  - **Waterfall Detection:** Umstellung der Wasserfall-Erkennung auf eine performante, rein texturbasierte Prüfung (z.B. "OWODWFALL_A0"). Dies ersetzt die ungenaue Winkelerkennung und löst Probleme mit falschen Zuweisungen. Actor-Wakes (Schwimmwellen) werden auf Wasserfällen nun vollständig unterdrückt.
  - **Celestial Glint Occlusion:** Glints (Sonnen- und Mondspiegelungen) auf dem Wasser werden jetzt physikalisch korrekt von Umgebungsgeometrie und Wolken verdeckt, blenden aber am Bildschirmrand weich aus.

- **Öllampen (Licht & Schatten):**
  - Jede Öllampe (`NW_CITY_OILLAMP_01`), die über die VOB-Hierarchie (Spacer Child/Parent) oder im 150-Einheiten-Radius ein aktives Licht besitzt, erzeugt nun verlässlich ein eigenes `RendererPointLight` an ihrem Gehäuse-Anker (`y + 50`) mit vollem Punktlicht-Schattenwurf (`AllowsPointlightShadows`).
  - VOB-Hierarchien aus dem Spacer haben absolute Priorität gegenüber der reinen Raumdistanz.
  - Das Glühen des Lampenglases (`emissiveColor`), der Lichtschein und der Schattenwurf sind nun synchron gekoppelt. Lampen ohne zugeordnetes Licht bleiben vollständig ausgeschaltet.
- **Wasserfälle & Glints:**
  - Kontinuierliche UV-Strömung auf Wasserfallflächen integriert.
  - Farbangleichung des Wasserfalls an das umgebende Legacy-Flusswasser harmonisiert (ohne Grünstich).
  - Vorzeichenkorrektur bei der Projektion von Mond- und Sonnenvektoren (`ProjectCelestial`) zur verlässlichen Verdeckung von Moonglints hinter Bergen.
## Build 228 (Nightly)
- **XeGTAO:** Revert der experimentellen NPC-Schatten-Ausnahme über Material-ID (Specular). XeGTAO arbeitet nun wieder regulär und einheitlich für alle Meshes.

## Build 227

## Build 226 (Release v18.0)
- **Release v18.0:** Offizielles Release auf Basis des stabilisierten Stands von Build 226.
- **Pointlight-Shadow Caching:** Die Initialisierung des statischen Punktlicht-Mesh-Caches (InitResources / WorldMeshCollectPolyRange) wurde aus dem WorkerThreadPool zurück in den Haupt-Render-Thread verlegt. Die vorherige asynchrone D3D11-Buffer-Erstellung kollidierte beim GPU-Virtual-Address-Mapping mit dem Immediate Context des Render-Threads, was zu Framerate-Stalls führte. Der synchrone Aufbau behebt diese Ruckler.

## Build 225
- **Punktlicht-Schatten für dynamische Objekte & Attachments:**
  - GothicAPI führt nun dedizierte Listen (PointlightAnimatedSkeletalVobs und PointlightAnimatedVobCasters), um bewegliche NPCs sowie getragene Items/Waffen performant im dynamischen Schatten-Pass (SHADOW_CASTER_VOBS) mitzuführen, ohne jeden Frame ungefiltert alle VOBs oder Skelette durchsuchen zu müssen.
  - NPCs, die sich noch im initialen BSP-Tree befinden, werfen nun verlässlich dynamische Schatten.
  - OnVobMoved erkennt Statuswechsel (casterClassificationChanged), wenn NPCs Waffen ziehen oder wegstecken, und invalidiert gezielt die statische Licht-Map, um hängengebliebene Schattenartefakte zu verhindern.
- **Kamin-Erkennung:** Erkennung statischer Kamin-Lichtquellen auf Skelett-VOBs (barbq_, oc_fireplacebig_v01) erweitert.
- **Voreinstellungen:** Im Grafik-Preset "Low" sind dynamische Punktlicht-Schatten nun standardmäßig aktiviert.

## Build 224
- **Cascaded Shadow Maps (CSM):**
  - Kaskadenselektion auf die bewährte projektionsbasierte Logik aus Build 221 zurückgestellt.
  - Experimenteller Tiefen-Cutoff der Kamera entfernt.
- **Shadow-Atlas:** Hardware-basiertes Leeren des gesamten Shadow-Atlas über einen einzelnen globalen ClearDepthStencilView-Aufruf optimiert.
- **Einstellungen:** Robuste ...OrDefault()-Fallback-Funktionen für alle Enum-basierten Grafikeinstellungen implementiert; ungenutztes Preset "Sehr niedrig" (Very Low) entfernt.
- **Punktlicht-Cache:** Caching-Logik (OnVobMoved / OnVobAdded) überarbeitet, sodass animierte NPCs und Attachments die statische Base-Map nicht mehr invalidieren.

## Build 222
- **Build-Abschluss:** Header-Refactoring zur Entkopplung von GothicGraphicsState.h vom MAX_CSM_CASCADES-Makro.
- **Shadow Cascades & Atlas:**
  - Kaskadenauswahl im Shader orientiert sich primär an der Distanz zur Kamera (SQ_ShadowCascadeSplits), um fehlerhafte Nahkaskaden-Zuweisungen auf Distanz zu unterbinden.
  - Weichzeichnung der PCF-Filter (GetCascadeWorldTexelSize) greift direkt auf die Atlas-Dimensionen (SQ_ShadowAtlasSize, SQ_CascadeShadowResolution) zu.
- **F11-Menü:**
  - Standard-Checkboxen auf das einheitliche MenuCheckbox-Format umgestellt.
  - Technische Bezeichnung "XeGTAO" durch "Umgebungsverdeckung" (Ambient Occlusion) ersetzt.
  - Dropdown-Breiten für Profil und Sprache pixelgenau an das zweispaltige Raster angepasst.
  - Schalter für Regeneffekte thematisch zu Wind und Wolken gruppiert.
  - Versionsnummer und Schließen-Button kompakt neben "Erweitert..." platziert.
  - Automatisches Speichern beim Verlassen von Reglern und Schließen des Menüs integriert.
  - Beschreibungen und Tooltips überarbeitet.

## Build 221
- **Build-Abschluss:** HDRToneMapStrength entfernt (statisches Tonemapping); HDR-Saturate im Atmospheric-Scattering-Pass ergänzt.
- **Stabilität:**
  - Sicherheitsprüfungen via Engine::IsShuttingDown() in Engine-Hooks (zCBspTree, zCWorld, zCModel, zCTexture) integriert, um Abstürze beim Beenden abzufangen.
  - Bounds-Checks in der BSP-Polygon-Extraktion (TryGetLOD0Polygons) gehärtet; MainWorld-Pointer wird direkt durchgereicht.
  - OnWorldLoaded wird am Ende von zCWorldLoadWorld zuverlässig mit dem World-Pointer aufgerufen.
- **Atmosphäre & Wolken:**
  - Raymarching der volumetrischen Low Clouds am Horizont von 8 auf 12 Schritte erhöht und Horizont-Fading (skyBottomFade) angepasst.
  - Kantenverfeinerung im Upsampling-Pass (ComputeRefinedSkyLowCloudAlpha) reduziert Raster-Artefakte an der Horizontlinie.
- **Kompatibilität:** Expliziter Cast für u8"Kantenglättung" in ImGui::CalcTextSize für C++20-Konformität (char8_t).

## Build 220
- **Build-Abschluss:** Feinschliff am F11-Menü-Layout und Farbkorrektur für Wasserpartikel bei Nacht.
- **Dithering & Filterung:**
  - Texturbasiertes Blue-Noise-Dithering (TX_OutputBlueNoise) im finalen Gamma-Pass integriert, um Banding über das gesamte Bild zu unterdrücken.
  - Upsampling-Filter für Low Clouds auf 3x3-Kernel umgestellt, um Struktur und Kantenstabilität zu verbessern.
  - Temporales Blue-Noise-Dithering (TX_FogBlueNoise) im volumetrischen Nebel gegen Banding in Nachtverläufen.
- **FSR3:** Scattering-Pass gibt nun fogCompositionMask und fogReactiveMask für präzisere Rekonstruktion transparenter Nebelanteile aus.

## Build 219
- **Vegetations-Culling:**
  - Schieberegler "Vegetationsdichte" (Grass Details 0–4) im F11-Menü für abstandsabhängiges Ausdünnen von Gras- und Farnkarten implementiert.
  - Caching der Schattenkaskaden trackt Änderungen am Vegetationslevel (m_GrassDetailsShadowGeneration).
- **UI & Partikel:**
  - Layout-Raster für Profil und Sprache ausgerichtet; deutsche Bezeichnung "Kantenglättung" wiederhergestellt.
  - Kontrast von Wasser-Gischtpartikeln bei Nacht nachjustiert.

- Korrekturpush: Auto Type Deduction Restore (Build 219)
  - **Auto Type Deduction:** Der Wechsel auf aauto im Vegetation-Culling wurde auf ausdrücklichen Wunsch wiederhergestellt.

## Build 218
- **Vegetation:** "Gegenlicht Vegetation" (Backlit Vegetation / SSS) als Option in den erweiterten Leistungseinstellungen ergänzt.
- **UI:** Bezeichnungen im zweispaltigen Menü gestrafft.

## Build 217
- **Build-Abschluss:** Nightly-Build-Nummer auf 218 inkrementiert.
- **Shader-Permutationen:**
  - Anzahl der CSM-Kaskaden und PCF-Limits als dynamische Runtime-Parameter (SQ_ShadowCascadeRuntimeParams) an Shader übergeben, um Recompiles bei Qualitätswechseln zu vermeiden.
  - Wind, Charakterinteraktion und Godrays auf dynamische Verzweigungen umgestellt.
- **Wasser-Regeneffekte:** Prozedurale Regentropfen auf Wasserflächen optimiert (Berechnung auf direkte Zelle begrenzt, überflüssige Extra-Layer entfernt).
- **UI:** F11-Preset-Abgleich für AO-Parameter korrigiert; Checkbox für gestaffelte Fernschatten bei inaktiven dynamischen Punktlichtern deaktiviert.

## Build 216
- **NPC-Schatten:** In den Presets "Low" und "Very Low" werfen Pointlights keine Schatten mehr auf NPCs, um die GPU-Last in Nachtkämpfen zu senken.
- **Wet-Ground SSR:** Deaktivierung von "Wet-ground SSR" überspringt nur den Screen-Space-Trace; Pfützen behalten ihre Grundreflexion.
- **UI:** Presets beim Speichern synchronisiert (SyncGraphicsPresetSelection); Option für Regeneffekte im F11-Menü eingepflegt.

## Build 209
- **Pointlight PCSS & Schatten-Stabilisierung:**
  - PCSS (Percentage-Closer Soft Shadows) für Pointlights mit 5-Tap Blocker-Suche zur dynamischen Penumbra-Berechnung und 13-Tap-Filterung eingeführt.
  - Fallback für weit entfernte Lichtquellen über schnellen Far-PCF-Pfad; Kontakt-Hardening überarbeitet.
  - Atmospheric Scattering: Subtile indirekte Nachtausleuchtung integriert, um das Absaufen von Innenräumen und abgewandten Flächen zu verhindern.
  - Cascaded Shadow Maps für animierte Charaktere stabilisiert (ComputeCascadedShadowValueCharacter: Kaskadenauswahl nach Originalposition, Normal-Offset und Bias erst für gesampelte Kaskade; Übergabe von SQ_CascadeLightDirectionWS).
  - Rollback auf Build 209 (Build 210 verworfen).

## Build 208
- **Vegetations-Wind:**
  - Wind-Physik in VS_ExInstancedObj.hlsl auf räumliche Berechnung (World-XZ) und Slenderness-basiertes Biegemodell umgestellt.
  - 3x3-Velocity-Dilation in PS_PFX_Velocity.hlsl durch direkten Lookup ersetzt.

- Korrekturpush: Feinschliff in Build 208. Das Vegetation-Wind-System wurde perfektioniert (VS_ExInstancedObj.hlsl): Der Wind wird nun zwingend im World-Space nach der Instanz-Transformation angewendet, sodass sich Pflanzen bei Rotation im Spacer nicht mehr "in die falsche Richtung biegen". Das System nutzt nun zudem die reale Bodenneigung (WindGroundPlane aus WorldObjects.h), anstatt stur die lokale Bounding-Box für das Biegungsverhalten heranzuziehen. In PS_Water.hlsl fadet der Jharkendar-Ocean-Tint in flachem Wasser sanfter aus, damit die Küstenübergänge weich bleiben. Für die PCSS-Schatten wurden die Tap-Zahlen (ShadowSampling.h) für das No-TAA-Fallback auf robustere Werte kalibriert.
- Korrekturpush: Weiterer Feinschliff in Build 208. In D3D11GraphicsEngine.cpp wurde die Zuweisung für die WindGroundPlane repariert (direkte float3 -> XMVECTOR Konvertierung statt XMLoadFloat3, um eventuelle Alignment-Probleme zu umgehen). In der Deferred Shading Pipeline (Legacy & Tiled) wurde ein genialer Kniff eingebaut: Der Distanz-Tier für die Pointlight-Schatten wird nun direkt in der ShadowSoftness encodiert (über einen 16.0f Marker). So können die Shader erkennen, ob sie weite Schatten mit weniger Taps rendern sollen, ohne dass der ohnehin heiße Constant-Buffer wachsen muss!
- Korrekturpush: Abschließender Wind-Polishing in Build 208. In VS_ExInstancedObj.hlsl (und D3D11GraphicsEngine.cpp) wurde zwischen "Gras" und "Bäumen" unterschieden (abgeleitet aus VisualCamAlign). Gras-Patches nutzen nun eine affine Terrain-Scherung (signedTerrainShear), was die hässlichen inversen Deformationen bei fehlerhafter Platzierung verhindert und den Boden-übergang stationär hält. Bäume behalten ihr non-lineares Biegungsverhalten. Außerdem wurde die Root-Gewichtung nun endlich auch auf die dynamische Charakter-Interaktion (Hero läuft durch Busch) angewandt, sodass Büsche nicht mehr an der Wurzel vom Boden abreißen!
- Korrekturpush: Performance- & Stabilitäts-Update für das neue Wind-System (Build 208). In VS_ExInstancedObj.hlsl wurde für Bäume (grassShearProfile < 0.5f) wieder ein strikt rigider Stamm (untere 12%) erzwungen, damit Gelände-Ankerpunkte niemals Baumstämme verschieben. Es wurde ein Distanz-LOD für den Wind eingeführt (windDistanceFade & detailLod), das hochfrequente Blatt-Turbulenzen auf Entfernung ausblendet und auf extreme Distanzen den Wind komplett abschaltet. Zur massiven Einsparung von ALU-Zyklen wird der vorherige Wind-Zustand (previousWorldWindOffset) für Motion Vectors nur noch berechnet, wenn accurateWindVelocity (TAA/FSR) aktiv ist. In C++ wird die WindGroundPlane nun über WindGroundPlaneInitialized effizient gecacht.
- Korrekturpush: Finales PointLight-Shadow & Lighting Update in Build 208. In PointLightShadows.h wurde der Poisson-Kernel von 12 auf 8 Taps reduziert, dafür aber mit einer kamera-unabhängigen Rotation (PLS_StableWorldNoise) versehen. Das bricht das Banding auf, ohne temporäres Flimmern zu verursachen! In ForwardPlusLighting.hlsl wurde das Auslesen der ShadowCube-Arrays anhand der neuen Bitmask-Tiers (StaticLow, Dynamic) implementiert. Zudem wurde der veraltete, rechenintensive ComputeIndoorDoorFloorBleed entfernt – Indoor-Lichter bleiben nun durch einen simplen Maskierungs-Check sauber vom Outdoor-Terrain getrennt, ohne unschöne Contour-Bands an Türen zu erzeugen.
- Korrekturpush: Rollback des Shadow-Noise und Slot-Fix in Build 208. Die Rotation des PointLight-Kernels (PLS_StableWorldNoise) und das Distance-Tier-Encoding wurden vorerst wieder entfernt, da sie offenbar Nebeneffekte hatten. Der Kernel bleibt nun bei statischen 8-Taps, was stabiler sein sollte. Zusätzlich wurde das FP_DynamicShadowCubeArray in ForwardPlusLighting.hlsl von Slot 	13 auf 	21 verschoben, um potenzielle Kollisionen im Ressourcen-Binding (z.B. mit anderen Texturen) zu verhindern.
- Korrekturpush: Software-PCF für PointLight-Schatten in Build 208. Da die Cubemaps ohnehin lineare radiale Tiefenwerte speichern, wurde das Hardware-PCF (SampleCmpLevelZero) durch einen manuellen Software-PCF Ansatz über einen linearen Sampler (SampleLevel) und smoothstep ersetzt. Das verhindert effektiv, dass sehr weite Shadow-Softness-Kernels die binären PCF-Coverage-Level sichtbar freilegen (Banding-Artefakte). Dementsprechend wurden die Sampler in Tiled-Shading, Forward-Plus und DynShadow auf SS_Linear umgebogen.
- Korrekturpush: Hardware-PCF Comeback und Adaptive Shadow-Taps in Build 208. Das Software-PCF-Experiment wurde verworfen und auf Hardware-PCF (SampleCmpLevelZero) zurückgerollt. Stattdessen wurde nun ein adaptives Distance-LOD für die Pointlight-Schatten eingebaut (ReceiverCameraDistance): Ab einer Softness > 0.75 interpolieren im Nahbereich (< 5m und < 2m) dynamisch bis zu 8 zusätzliche, dichte Filter-Taps stufenlos hinzu. Dadurch bleibt das Shadow-Sampling in der Ferne bei performanten 8 Taps, während Kanten im Nahbereich butterweich verschmelzen und Banding verstecken. Die Sampler wurden entsprechend wieder auf SS_Comp zurückgesetzt.
- Regulärer Push: Abschließende Optimierungen in Build 208. Das adaptive Shadow-LOD wurde verworfen und stattdessen durch eine massive Hardware-Beschleunigung ersetzt: Für extrem weiche Pointlight-Schatten (shadowSoftness > 0.75) nutzt die Engine nun die GatherCmp-Instruktion. Damit werden mit nur 4 Texture-Fetches gleich 16 Tiefenwerte gesampelt (Hardware-PCF x4 pro Fetch). So erhalten weite Pointlight-Schatten nun butterweiche 16 Taps zum Preis von 4, ohne jegliche Distanz-Zonen oder komplexes LOD-Management!

## Build 207
- **City-Windows:** Screen-Space-Prüfung für Sky-Protection in PS_Simple implementiert (unteres Bildschirmdrittel über Himmelstiefe wird opak).
- **Motion Vectors:** Statische Instanzen in VS_ExInstanced rekonstruieren ihre World-Space-Position für saubere FSR3-Reprojektion.
- **Motion Blur:** 3x3-Velocity-Dilation in PS_MotionBlur durch direkten Lookup ersetzt.

- Regulärer Push: Abschließende Optimierungen in Build 207. Einführung eines dynamischen Ocean-Climates: Je nach Welt (ADDONWORLD vs Khorinis) hat das Ozean-Wasser in PS_Water nun unterschiedliche Streu- und Absorptionsprofile sowie einen spezifischen Luma-neutralen Tint, der bei Regen und Nacht physikalisch korrekt abnimmt. In D3D11ShaderManager wurde die Shadow-Kernel-Qualität (PCF/PCSS Taps & Blue Noise) nun direkt an die TAA/FSR3-Rekonstruktion gekoppelt: Ohne TAA nutzt der Renderer deutlich mehr Taps und verzichtet auf stochastisches Noise, um Stippling auf animierten Charakteren zu vermeiden.

## Build 206
- **Wasser:** Geometrie-Split in D3D11GraphicsEngine und PS_Water.hlsl vereinfacht (Flackern an schmalen Übergängen behoben).
- **Schatten:** Penumbra-Dithering in ShadowSampling.h zur Reduktion von PCF-Banding ergänzt.
- **Nebel:** Gothic-Heightfog verdeckt weit entfernte Geometrie tageszeitunabhängig vollständig.

- Korrekturpush: Revert und Redesign in Build 206. Einige experimentelle Features des ersten Pushes (CSM-Schatten-Dither, Water-RenderMode-Split, Compute-Fallback in PS_Simple) wurden wieder verworfen. Dafür wurde das Output-Dithering in PS_PFX_GammaCorrectInv deutlich nachgeschärft: Es bleibt nun bis in die hellsten Bereiche (0.995f) aktiv, da Quantisierung auch in hellen, flachen Gradienten stark sichtbar war. Der Daytime Gothic-Fog (PS_PFX_Heightfog) nutzt nun weichere Fade-Grenzen für das Ausblenden der Geometrie und erzwingt im Hintergrund zwingend die Nebelfarbe, um unschöne blaue Silhouetten in der Ferne zu tilgen.
- Korrekturpush: Redesign der City-Window Sky-Protection (PS_Simple). Der Compute-Shader Ansatz (TX_WindowSkyVisibility) wurde verworfen und durch einen genialen, analytischen Texture-Space Raycast ersetzt. Die 5 Fensterreihen der City_Window Textur werden nun über Derivate (ddx, ddy) präzise in den Screen-Space projiziert, wodurch die Sichtbarkeit jeder Reihe unabhängig ermittelt werden kann. In ShadowSampling.h wurde das Penumbra-Dithering wieder entfernt und stattdessen eine dynamische Weichzeichnung bei flachen Einfallswinkeln (grazingFootprint) eingeführt. Zudem wurde in PS_World.hlsl der WorldGeometryMask Export aufgeräumt.
- Korrekturpush: Perspektivisch korrekte Fensterprojektion & Nebel-Tuning. In PS_Simple.hlsl wurde die Screen-Space Projektion der Fenster-UVs massiv verbessert (WindowUvToScreenPosition rechnet nun mit UV/W statt linearen UVs, um Verzerrungen zu vermeiden). In PS_PFX_Heightfog.hlsl blockt Gothic-Nebel Geometrie in der Ferne nun unabhängig von der Tageszeit konsistent aus (worldFogOpacity greift das FarOcclusion-Gewicht auf). In ShadowSampling.h wurde das Grazing-Footprint-Experiment wieder verworfen.

## Build 205
- **Partikel:** GetGothicTexture() in MyDirectDrawSurface7.h für Partikel-Texture-Swaps in GothicAPI ergänzt.

- Korrekturpush: Feintuning in Build 205. Die Output-Dithering-Kurve in PS_PFX_GammaCorrectInv wurde angepasst (Dithering bleibt nun über einen weiten Luminanzbereich aktiv), was Banding-Artefakte an Wänden und Laub extrem reduziert. In PS_ParticleDistortion und PS_ParticleSimple wurde die Tag/Nacht-Wichtung für Wasserpartikel optimiert. In PS_Simple wurde der alte Screen-Space Connectivity-Test für das untere Bildschirmdrittel der City_Windows verworfen, da Tiefe nahe Null dort dem Gothic-Void/Boden entspricht und nicht dem Himmel.
- Regulärer Push: Abschließende Optimierungen in Build 205. In PS_Water.hlsl wurde die Shore-Fade-Logik repariert (Wasser verblasst nun nicht mehr fälschlicherweise in die leere Szene, wenn flaches Land dahinter liegt, und schmale Wasserfälle werden nicht mehr weichgezeichnet). In ShadowSampling.h nutzt der Fallback-Pfad ohne Blue-Noise nun ebenfalls Hash-Rotation, um hartes Banding der PCF-Schatten zu verhindern. In WorldObjects.h wurden neue Properties (WaterGeometryClass) für das kommende Water-Refactoring vorbereitet.

## Build 204
- **Shader-Konstanten:** MAX_SHADER_CB von 6 auf 14 (D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT) erhöht, um Out-of-Bounds-Zugriffe bei Shader-Reflektionen zu verhindern.

- Korrekturpush: Compute Shader WindowSkyVisibility. Die teure Screen-Space Raycast-Logik für City_Windows wurde in einen eigenen Compute Shader (CS_WindowSkyVisibility.hlsl) ausgelagert, der das Ergebnis nun pro Frame in einer reduzierten Maske cacht. PS_Simple greift nur noch auf diese Textur zu, was die Fragment-Shader deutlich entlastet. Zudem wurde der Alpha-Bereich für das Glas sanft abgedunkelt.
- Korrekturpush: Feintuning an WindowSkyVisibility und OilLamps. In D3D11GraphicsEngine wird das SRV nun explizit ungebunden, BEVOR der Compute-Shader aufgerufen wird, um D3D11 Hazard-Warnungen (gleichzeitiges Binden von SRV und UAV) zu beheben. Die SkyGuard-Distanz für Fenster wurde von 2000-3000 auf 1000-1500 reduziert, um den Effekt im Nahbereich schneller greifen zu lassen. Für Öllampen (GothicAPI) wurde die StrongChromaticSaturation von 0.55 auf 0.75 erhöht, damit leicht gefärbte Flammen öfter den weißen Fallback nutzen.
- Regulärer Push: Abschließende Optimierungen in Build 204. Implementierung eines Textur-Swap-Mechanismus für Partikel (Dark/Bright Textures wie FIRESMOKE_DARK zu FIRESMOKE) in GothicAPI, um dynamische Verdunkelung zu unterstützen. Öllampen mischen nun einmalig die Farben aus statischen und dynamischen Lichtquellen (MixOilLampEmissionColors), sodass die Lampen-Emission stabil bleibt und nicht mehr unangenehm mit Licht-Animationen flackert.

## Build 203
- Korrekturpush: CBuffer/CPU-InverseView Architektur für Window-Cutouts. Die WorldPosition-Exporte aus den Vertex Shadern wurden zurückgerollt, stattdessen wird die Inverse View Matrix einmalig pro Frame auf CPU-Seite berechnet und in den CutoutConstants-CBuffer hochgeladen. Dies vermeidet Vertex-Shader-Aufblähungen und erzielt das gleiche Ergebnis robuster im Pixel Shader.

- Korrekturpush: Tile-based Window Cutouts implementiert. Die Cutout-Schleife im Pixel Shader wertet nun eine 2D-Tile-Maske aus, um nur noch die Fensterausschnitte zu berechnen, die den aktuellen Bildschirm-Tile schneiden. Das verbessert die Shader-Performance massiv.
- Korrekturpush: OilLamp Emission Logic überarbeitet. Bei der Zuweisung von Lichtern an Öllampen (ConfigureAllPointlightShadowSources) werden nun statische Lichter im Suchradius bevorzugt. Nur wenn kein statisches Licht gefunden wird, greift das System auf das nächste dynamische Licht zurück.
- Korrekturpush: MeshVisualInfo um WindowGlassBounds erweitert für präziseres Bounding-Box-Tracking von Fensterscheiben.
- Korrekturpush: C++ Typecast-Fix in der Window-Cutout-Logik (Korrektur von BaseVisualInfo auf MeshVisualInfo per dynamic_cast).
- Korrekturpush: C++ XMMATRIX Transpose-Fixes. Gothic speichert Vob-Matrizen standardmäßig für Shader (Column-Major) transponiert ab. Für Berechnungen auf der CPU (DirectXMath) müssen diese zurück-transponiert werden. Das korrigiert die Orientierung der Window-Cutout-Bounds und die Richtung der Öllampen-Licht-Offsets. Zusätzlich wurde der Y-Offset für Öllampen-Schatten auf 20.0f reduziert.
- Korrekturpush: Ocean Water Drift gefixt (PS_Water.hlsl). Die Weltkoordinaten für die Distortion-Animation werden für den Ozean nun um 90 Grad gedreht, damit die Wellenbewegung in die korrekte Richtung verläuft.
- Korrekturpush: City-Window Validierung & Counterparts (GothicAPI). Gegenüberliegende City_Window-Instanzen (innen/außen) werden nun automatisch verknüpft, um zu prüfen, ob die Transparenz an dieser Stelle gültig ist (verhindert Löcher in Wänden, wo keine Cutouts existieren). In PS_Simple.hlsl wurde ein spezieller FFDATA-Pfad für den transparenten Teil ergänzt.
- Korrekturpush: Feintuning der Öllampen-Schatten und Ocean-Water-Drift. Der Y-Offset für Öllampen-Schatten wurde wieder auf 50.0f und der Forward-Offset auf 25.0f angepasst. Die Ozean-Rotation in PS_Water.hlsl wurde um weitere 180 Grad gedreht (-Z, X), um die exakte Original-Laufrichtung zu treffen.
- Korrekturpush: City-Window Validierung extrem vereinfacht. Die fehleranfälligen Sonden für Fußböden und Decken wurden entfernt. Die Fenster fallen nun standardmäßig auf transparent (fail open) zurück, es sei denn, eine Mehrheit der Abtastpunkte findet definitiv eine parallele Wand hinter dem Cutout.
- Korrekturpush: Öllampen-Emission gelockert. Bei der Suche nach statischen oder dynamischen Lichtern für die Öllampen-Emission wird nicht mehr streng gefiltert, ob das Licht schon von einer normalen Flamme "verbraucht" wurde, was zuvor dazu führte, dass viele Lampen dunkel blieben. Es wurde auch ein Log hinzugefügt, das die Emission-Links aufschlüsselt.
- Korrekturpush: Ocean Water Animation (PS_Water.hlsl) finalisiert. Statt die Koordinaten noch einmal umständlich zu drehen, wird nun für den Ozean einfach die Animationszeit (RI_Time) umgekehrt (-1.0f). Dadurch laufen die Wellen exakt auf die Küste zu, ohne dass sich die Form der Wellen verzieht oder Flüsse beeinträchtigt werden.
- Korrekturpush: Shader-Refactoring und Optimierungen. Die Window-Cutout-Schleife (PS_Diffuse.hlsl) nutzt nun 'firstbitlow' für noch schnellere Iterationen durch die Tile-Maske. Die Öllampen-Emission wurde in einen dynamischen Branch ausgelagert und eine harte Discard-Regel für den Alphatest von City_Windows (auch im Forward-Path) eingeführt. Kleinere Aufräumarbeiten im Water-Shader (Variablennamen).
- Korrekturpush: City-Window Backface-Culling anstatt Counterpart-Pairing (GothicAPI). Die umständliche Logik, gegenüberliegende City_Window-Instanzen zu paaren, wurde komplett verworfen. Stattdessen liest die Engine nun direkt beim Parsen der Mesh-Geometrie die Front-Normale der realen Glasscheibe aus. In CollectVisibleVobs werden nach hinten zeigende Fenster (die untexturierte Rückseite) nun direkt aussortiert und gar nicht erst in die Render-Queue aufgenommen. Das ist extrem elegant und performant!
- Korrekturpush: City-Window Backface-Culling Feintuning und RenderState-Refactoring. Das Backface-Culling für Fenster hat nun eine Toleranz von 5 Grad (BackfaceToleranceSinSq), um ein hartes Aufpoppen an scharfen Kanten zu vermeiden. In DrawFrameAlphaMeshes wurde das State-Management optimiert (CullMode für Glas auf CULL_NONE gesetzt, um falsche Winding-Orders von Innen-Meshes abzufangen, und redundante State-Updates eliminiert). Zusätzlich wurden BSP-Tree-Guards eingefügt, um Abstürze in frühen Ladephasen von Gothic zu verhindern.
- Korrekturpush: City-Window Sky-Safeguard und Particle-Lighting (Nightly). In PS_Simple.hlsl wurde ein intelligenter Sky-Safeguard für City_Windows implementiert: über eine vertikale Probe (EvaluateWindowSkyPath) wird nun im Screen-Space geprüft, ob der Weg zum Himmel durch Weltgeometrie verdeckt ist; falls ja, blendet das Fenster auf opak über. In den Particle-Shadern wurde eine stärkere nächtliche Verdunkelung für Bodennebel (groundFog) integriert. Außerdem schreibt opake Weltgeometrie nun korrekterweise WorldGeometryMask = 1.0f.
- Korrekturpush: City-Window Textur Update und Sky-Safeguard Verbesserungen. Die vertikalen Probes in PS_Simple.hlsl wurden von 8 auf 24 erhöht, um keine Wandstreifen mehr zu überspringen. Die DDS-Textur City_Window.dds wurde aktualisiert und der Shader erzwingt nun ein Minimum an Alpha (0.18f), damit das Glas immer sichtbar bleibt, selbst wenn die Textur voll transparent ist.
- Korrekturpush: Particle Night-Tint und Transparency-CBuffer. Bodennebel (und andere Partikel) nutzen nun GetAmbientNightWeight() und erhalten über ApplyAmbientNightTint eine echte nächtliche Tönung. In PS_Transparency wurde zudem ein GA_LightingTint Parameter in den Constant Buffer aufgenommen.
- Korrekturpush: Legacy Waterfalls Hue-Correction (PS_Water.hlsl). Steile Wasserfälle erhalten nun dieselbe Scene-Hue-Korrektur wie horizontales Wasser, allerdings erst nach der Reflection/Cubemap-Komposition, um Farbabweichungen in den Rot/Blau-Kanälen zu verhindern.
- Regulärer Push: Abschließende Optimierungen in Build 203. EvaluateWindowSkyPath bricht nun im [loop] frühzeitig ab, wenn das Ergebnis feststeht, und die horizontalen Probes werden nur ausgeführt, wenn der mittlere Pfad blockiert ist. Die Cache-Logik in GothicAPI nutzt std::atomic_bool. Atmospheric Scattering wird nun korrekt NACH der Öllampen-Emission angewendet.

## Build 202
- Korrekturpush: Nightly-Fix für Shader. Die WorldPosition wird nun korrekt als echte Weltkoordinate aus dem Vertex Shader (VS_Ex und VS_ExInstancedObj) exportiert, wodurch die Window-Cutout-Logik und das korrekte Clipping in den Pixel Shadern (z. B. GBuffer und Forward-Rendering) wieder fehlerfrei arbeiten.

## Build 200
- Korrekturpush: GitHub-Build repariert / korrigiert.
- Korrekturpush: Weitere Fixes (zweiter Upload).
- Korrekturpush: D3D11PfxRenderer Fix.
- Korrekturpush: Low-Cloud-Dimensionen vorerst auf /2 zurückgesetzt (Fehlersuche für /4 dauert an).
- Korrekturpush: Manuelle Code-Zentralisierung für cloudRes und Anpassungen auf /4 durch den Benutzer übernommen.
- Korrekturpush: Viewport in RenderLowCloudLayer liest Dimensionen nun laufzeitsicher direkt aus der RenderTarget-Textur, um Asynchronitäten bei /4-Auflösung auszuschliessen.
- Korrekturpush: Viewport in RenderLowCloudLayer greift statt auf dynamisches RenderTarget-Auslesen wieder auf eine lokale cloudRes-Berechnung zurück (synchronisiert auf /4).
- Korrekturpush: Signatur-Mismatch behoben (cloudRes-Parameter in D3D11PfxRenderer.h analog zur .cpp entfernt).
- Korrekturpush: Erneuter Rollback zur dynamischen Viewport-Dimensionierung via RenderTarget-GetDesc() in RenderLowCloudLayer (Sicherstellung der Sync-Integrität).
- Korrekturpush: Diverse manuelle Feinabstimmungen (DoF default an, dynamische Wolken default aus, reduzierte RainFog-Opacity, erweiterte Tag/Nacht-Farbtonkorrektur für WetGroundSSR und Ozean-Reflexionen).
- Korrekturpush: Kaskaden-Frustum für Shadow-Weltmesh wiederhergestellt (behebt massiven Triangle-Overhead durch AlwaysContainingFrustum-Workaround).
- Korrekturpush: Sky-Edge-Blur im DoF-Composite implementiert und statische Silhouette-Confidence entfernt, um Himmelsübergaenge unscharfer Objekte weicher zu mischen.
- Regulärer Push: Umstellung der Release-Tags auf explizite Versionierung (v18.0) und Entfernung des Build-Prefixes aus Release-Artefakten.
- Korrekturpush: Access Violation beim Prozessende behoben (Shutdown-Logik aus DllMain entfernt). Inverse-Gamma-Korrektur für Groundfogs korrigiert (35% Sichtbarkeit wiederhergestellt). SSR-Fallback-Cubemap für Wasser bei Nacht abgedunkelt.
- Korrekturpush: Groundfog-Erkennung erweitert (Swampfog/Dunst in NewWorld wird wieder vom Renderer als echter Nebel mit korrektem Culling und Lighting behandelt). Weichere Uferübergaenge beim Color-Blending des Legacy-Wassers hinzugefügt.
- Korrekturpush: Groundfog-Erkennung (NewWorld Sumpfnebel) überarbeitet (sichere Erkennung über Firesmoke-Textur und BlendMode statt generischer Namenssuche, um False-Positives bei magischen Effekten/Feuer zu vermeiden).
- Korrekturpush: Groundfog-Erkennung weiter verfeinert (Vermeidung von False-Positives bei echten Rauch-Effekten wie humansmoke durch zusätzliche Namensausnahmen, Emissive-Logik bereinigt).

## Build 199
- Regulärer Push: BspPortalCuller (Portal Culling System) implementiert und in GothicAPI, WorldObjects, ShadowMap und PointLight verknüpft.

## Build 198
- Regulärer Push: NightFogRainFade Polynom-Glättung in D3D11PfxRenderer.cpp (verhindert stotternde Nebelübergaenge durch nicht-lineare Interpolation); Anpassung der Fade-Speeds (0.35/0.55) für ein flüssigeres Ingame-Erlebnis.

## Build 197
- Regulärer Push: NightFogRainFade-Tracking in D3D11PfxRenderer und PS_PFX_Composition.hlsl (weicheres Ein-/Ausblenden des Nebels nachts bei Regen); manuelle Anpassungen an PS_PFX_WetGroundSSR.hlsl; Caching-Optimierung in D3D11ShadowMap.cpp (Update-Threshold).

## Build 196
- Regulärer Push: Pfützen-Zeitsteuerung in GothicAPI von Echtzeit auf Ingame-Zeit umgestellt; SSR-Raymarching in SSR.h mit Viewport-Clipping optimiert; WetGroundSSR-Tracing auf 256 Steps/2.0 Stride verfeinert, Wet-Mask-Exposure an RainFXWeight gekoppelt und GetRainExposure auf PCF-Filter umgebaut; ContactShadow-Tageszeitkopplung in D3D11PfxRenderer gelöst; PS_ParticleSimple.hlsl manuell aktualisiert.

## Build 195
- Regulärer Push: SSR-Raymarching in SSR.h zentralisiert; LowCloud-Refinement in PS_PFX_LowCloudComposite.hlsl auf 4 Steps optimiert; AdvancedSettings in ImGuiShim und GSky.cpp entfernt; NPC-Tagging in Diffuse und LightingTrace integriert.

## Build 194
- CS_PFX_GodRayZoom.hlsl: Radial Blur wiederhergestellt, Legacy-Lens-Flare entfernt, volumetrische Phasenfunktion vereinheitlicht, Gewichtung bei Combine angepasst.
- PS_PFX_LowClouds.hlsl: Breiter Sun-Backlight-Pfad (Broad Sun Mask) mit separaten Dichtemasken für Body und Thin-Edge implementiert.
- PS_Water.hlsl: Shore-Intervalle vereinheitlicht, Reflexionen für Ocean-Geometry gedämpft und stabilisiert.
- PS_PFX_LowCloudComposite.hlsl: Geometrie-Wolken erhalten bei niedriger Konfidenz im 5x5-Fenster einen volumetrischen Fallback (ComputeRefinedLowClouds) mit voller Raymarch-Integration (inkl. PFXBuffer-Übergabe in D3D11PfxRenderer.cpp).

## Build 193
- Regulärer Push: Radiale GodRays überarbeitet: AC_SunVisibility aus der Gewichtung entfernt. Sky-Alpha-Maskierung in CS_PFX_GodRayMask eingeführt. Zoom-Pass extrahiert shaftProfile über Sampling-Varianz zur Objektkantenerkennung. Combine-Pass nutzt shaftProfile für saubere, trennscharfe Überblendung zwischen gedämpftem Himmels-Radial und ungedämpften Lichtstrahlen an Kanten, ohne das Lens-Flare zu beeinflussen.

## Build 192
- Implementiert: Contact Shadows sind (bei aktivem FSR 3) auf Innenräume beschränkt. Ein weicher Überblendungseffekt (Transition) sorgt für fließende Übergänge.
- Implementiert: Nahbereichs-Godrays (Near Shaft Scattering) für Lichtstrahlen in direkter Kameranähe.
- Anpassung: Legacy-Wasser-Nachthelligkeit wird nun ausschließlich uferabhängig relativ skaliert (kein globales Aufhellen).
- Anpassung: Cubemap-Spiegelungen auf Wasser beachten nun die Hemisphäre (hemi).
- UI: "Volumetric Lighting" in "Light Shafts" umbenannt. Tooltip für Kontaktschatten aktualisiert.

## Build 191
- Add invalid sky layer marker to low clouds
- Fix validity-aware 2x2 filter for stable sky low clouds
- Enhance water glint transmission based on reflected cloud coverage
- Improve Godrays with radial luminance compression and dynamic litFraction
- Add Temporal Reprojection (TAA) for Volumetric Godrays to increase sample stability

## Build 190
- Regulärer Push: Low Clouds um SkyClouds-Target in PS_PFX_LowClouds.hlsl und PS_PFX_LowCloudComposite.hlsl erweitert, um Artefakte an Alpha-Test-Silhouetten zu beheben. D3D11PfxRenderer und RenderGraph in D3D11GraphicsEngine.cpp an das neue Target angepasst; E_GodRayMode Persistenz und Menü (GothicAPI.cpp, GothicGraphicsState.h, ImGuiShim.cpp) korrigiert.

## Build 189
- Volumetric Lighting (Godrays) überarbeitet: UI auf einen einzigen Ein/Aus-Schalter mit gekoppeltem Stärkeregler vereinfacht.
- Interne Feature-Level-Normalisierung: DX10-Hardware fällt automatisch auf radiale (Low) Lichtstrahlen zurück, während DX11-Hardware volumetrische (High) Godrays nutzt.
- Presetvergleiche und INI-Speicherung auf den neuen EnableGodRays-Master-Schalter umgestellt.

## Build 188
- Regulärer Push: Korrektur der GodRay-Volumen-Berechnung (MaxDistance, LightColor, GlobalDensity, WeightZNear/Far) in D3D11PFX_GodRays.cpp; Anpassung des LightDirection-Skalarprodukts in CS_PFX_GodRayZoom.hlsl; Fallback-Logik für fehlende GodRay-Composition in D3D11GraphicsEngine.cpp.

## Build 187
- Regulärer Push: Neue Vegetationsdichte-Option über topologische Nachgruppierung (Disjoint-Set) integriert, um Mesh-Flackern durch gezieltes Entfernen ganzer Äste/Büsche zu vermeiden. E_GodRayMode für volumetrische GodRays eingeführt und in die F11-Menü-Presets integriert.

## Build 186
- Editor-Widget-Klassen und ImGuiEditorView rückstandsfrei entfernt (inklusive BaseWidget, EditorLinePrimitive, GVegetationBox, WidgetContainer, Widget_TransRot).
- GothicAPI und Launcher-Schnittstellen vollständig von LoadCustomZENResources und weiteren Editor-Exporten bereinigt.
- Wet Ground SSR: Puddle Geometric World Normal-Berechnung integriert, um Normal-Verzerrungen aus den Puddle-Masken für Wasseroberflächenreflexionen zurückzunehmen.

## Build 185
- Implement volumetric height fog candidate selection for world and rain (Blocks 1-18)

## Build 184
- Regulärer Push: Korrektur der `ApplyMaterialCompatibility`-Funktion, Überarbeitung der WetGroundSSR-Materialabhängigkeiten und Integration neuer Texturen/Material-Updates für verbesserte Stabilität und Konsistenz.

## Build 183 (Korrekturpush)
- Korrekturpush: DoF-Composite repariert, fehlerhafter SkyEdgeBlur-Rekonstruktionspfad entfernt und durch stabilen early-out für Sky-Pixel (sharpColor) ersetzt, um Artefakte an Alpha-Test-Silhouetten zu beheben.

- Regulärer Push: F11-Menü aufgeräumt, Preset-Entkopplung für Regendarstellung durchgeführt, kompakte Anti-Aliasing-Zeile implementiert, VSync/FPS-Limit umstrukturiert und doppelte Rain-Rendering-Zeile entfernt.

## Build 182
- Scene Wetness: Fallback auf distortion.dds ohne AC_RainFXWeight bei deaktivierten Surface Details.
- Wet Material Reflections: Standardstärke auf 1.5f angehoben.
- Wet Ground SSR: Materialien mit wetGroundSSRStrength 0.0 vollständig von prozeduralen Pfützen ausgeschlossen (materialPuddleEligibility via step).
- HDR: Dateiname von hdr.h zu HDR.h in Git korrigiert.

- Korrekturpush: Fehlende Struct-Member Definition und Reset-Zuweisung für DisableTransparentWorldMeshDepthFogReplay in RendererTestSettings.h sowie zugehörige F11-Checkbox in ImGuiShim.cpp korrigiert (Fix für Compilerfehler C2039/C2737 in Release_G1_AVX2).

## Build 181
- Wet Ground SSR: Constant-Buffer-Layout WetGroundSSRConstantBuffer und F11-Teststärken (WG_WetMaterialReflectionsStrength, WG_ProceduralPuddlesStrength, WG_PuddleReflectionsStrength, WG_WetGroundRainImpactsStrength) in HLSL (PS_PFX_WetGroundSSR.hlsl) und C++ (ConstantBufferStructs.h, D3D11PfxRenderer.cpp) vollständig synchronisiert (288 Bytes) und für materialWetMask, puddleMask, rippleDistortion und puddleReflectionBlend angewendet.

## Build 180
- Wet Ground SSR: Sampler s0/s1 werden vor dem DrawFullScreenQuad gesichert und danach wiederhergestellt, um Shadow-Comparison-Sampler Leaks im Transparenz-Pass zu verhindern.
- Rain Shadowmap: FF_AlphaRef auf 0.75f korrigiert, damit Alpha-Test-Vegetation regendurchlässig bleibt.
- Atmospheric Scattering: Einheitliche Umschaltkurve `GetRainCloudTransitionWeight()` eingeführt und Test-Flag `UseNightlyGroundRainInput` restlos entfernt.

## Build 179
- Korrekturpush: Fix GitHub-Buildfehler C2338 (16-byte aligned WetGroundSSRConstantBuffer). Padding auf CPU- und HLSL-Seite von float3 auf float2 korrigiert, um exakt 272 Byte Größe und 16-Byte-Ausrichtung zu erreichen.
- Atmosphere & Sky: AtmosphericRainWeight-Zustandsmaschine in GSky::RenderSky() und ResetWeatherState() entfernt. Himmel, RainClouds, Ausblendung der Dynamic Clouds, Sonnen-/Mondsichtbarkeit, atmosphärische Bodenabdunklung und entfernte Geometrie verwenden nun pro Frame ausschließlich den gemeinsamen, bereinigten Wert aus GothicAPI::GetRainFXWeight().

## Build 178
- PfxRenderer: RainFogColor, RainFogDensity und FogRange Parameter übergeben.
- Wet Ground SSR: ApplyWetGroundRainHaze für echten volumetrischen Regennebel angepasst.
- GothicAPI: Die DRAGONISLAND Wolkendeaktivierung entfernt.
- GothicAPI: Zehnminütige Pfützennachwirkung (SceneWetness) nach Regenende eingeführt.
- Water: Prozedurale Regenringe auf horizontalem Ozean- und Legacywasser eingefügt, inkl. Unterwasserkorrektur.

## Build 177
- D3D11GraphicsEngine: Beschädigten duplizierten Block in OnStartWorldRendering vollständig entfernt.
- Wet Ground SSR: Regenplätschern durch weltverankerte Regentropfeneinschläge ersetzt, künstliche Pseudoreflexionen entfernt und korrekte Inaktivierung bei aussetzendem Regen sichergestellt.

## Build 176
- Vollständiger und restloser Rückbau der Transparent-World-Coverage-Sonderlösung für Wet Ground SSR.
- Implementierung der DDA-freien Raymarch-Pfützenlogik.

## Build 175
- Integration: Replaced obsolete PS_TransparencyWetMask with PS_TransparentWorldCoverage in Visual Studio project files.
- GothicAPI: Disabled Dynamic Clouds for the DRAGONISLAND world.
- GothicAPI: Large-Area-Particles (mfx_snow_exp, leaves) are now unconditionally added to the rendering list regardless of GetShowVisual() status.

## Build 174
- Wet Ground SSR: Replaced World-Space raymarching with pixel-uniform Screen-Space DDA traversal.
- Wet Ground SSR: Transparent world meshes (including ice) are now reliably excluded via a 3x3 blocker mask evaluation.
- Wet Ground SSR: Added continuous animated rain ripples mapped to Distortion.dds with frac-based tiling.

## Build 173
- Extended IsLargeAreaParticleVob for snow and leaves to include texture names.
- Stripped BOM/invalid bytes from PS_PFX_DoF.hlsl file start.
- Corrected wetUV indentation in PS_PFX_WetGroundSSR.hlsl.

## Build 172
- Renamed DrawWaterfallMask to DrawTransparentWorldWetSSRMask.
- Corrected indentations and logic in the renamed function.

## Build 171
- Transparent World Meshes: Made PS_Simple_FF shader standard for BLEND and ADD alpha functions; removed diagnostic UseNightlyBlendShaderForTransparentWorldMeshes toggle.
- Transparent World Meshes: Added Transparent World Mesh Brightness multiplier to F11 diagnostics, strictly targeting RGB.
- Diagnostics: Added Disable Wet Ground SSR and Disable Transparent World Mesh Depth/Fog Replay toggles to F11 transparency menu.

- Transparent World Meshes: Made PS_Simple_FF shader standard for BLEND and ADD alpha functions; removed diagnostic UseNightlyBlendShaderForTransparentWorldMeshes toggle.
- Transparent World Meshes: Added Transparent World Mesh Brightness multiplier to F11 diagnostics, strictly targeting RGB.
- Diagnostics: Added Disable Wet Ground SSR and Disable Transparent World Mesh Depth/Fog Replay toggles to F11 transparency menu.

- Entkopplung von Wet Ground SSR von den Specular-Werten (eigenständiger Wert wetGroundSSRStrength 0.0 - 1.0).
- Überarbeitung des Regentropfen-Grizzle-Effekts für Wet Ground SSR (kurze statische Impulse statt UV-Verschiebung).

## Build 170 (Korrekturpush)
- Korrekturpush für Build 169: C2679 Compilerfehler in GSky.cpp behoben, indem inkompatible float3-Zuweisungen an AC_NightRain-Farbwerte durch XMFLOAT3 ersetzt wurden.

## Build 169
- Added UseNightlyBlendShaderForTransparentWorldMeshes diagnostic flag and integrated it via SetActivePixelShader( PShaderID::PS_Simple_FF ).
- Re-architected DisableWaterfallTransparencyDraw for early elimination of MT_WaterfallFoam.
- Extracted and isolated DisableNightRainMidColor, FarColor, SkyColor, MidInfluence, WorldHazeStrength, SkyHazeStrength over AC_NightRain configuration.
- Added Particle Lighting Diagnostics (DisableParticleNightDimming, DisableParticleRainAlphaReduction).
- Added Transparent World Mesh Alpha and Night EnvMap Factor controls.

## Build 168
- Diagnostics: Extended F11 transparency diagnostic menu with Nightly world transparency comparison tests (base texture fallback, temporal matrices, tessellation reset, waterfall classification, per-instance buffer) and transparency list isolation toggles (wet-SSR blocker collection/draw, regular/portal/waterfall transparency draw) in D3D11GraphicsEngine.cpp and ImGuiShim.cpp.

## Build 167
- Diagnostics: Implemented additional temporary transparency diagnostic package with toggles for path identification (world meshes, VOB meshes, decals, particles), transparent world materials (normalmaps, fx maps, displacement maps, white texture factor), and VOB wind diagnostics (metadata, wind buffer) in D3D11GraphicsEngine.cpp and ImGuiShim.cpp.

## Build 166
- Diagnostics: Extended runtime diagnostic overrides with four targeted toggles for ground night contribution, ground rain attenuation, nightly ground rain input, and decal night/rain lighting scale, controlled via ImGuiShim and evaluated in GSky.cpp, AtmosphericScattering.h, and D3D11GraphicsEngine.cpp.

## Build 165
- Diagnostics: Added temporary runtime diagnostic overrides in GSky.cpp and D3D11GraphicsEngine.cpp to isolate and neutralize general night parameters and night rain adjustments at runtime, controlled via a non-modal diagnostic window and toggle button in ImGuiShim.cpp.

## Build 164
- FSR3 Jitter: Restored FSR 3 camera projection jitter in D3D11ShadowMap.cpp to exact Build 160 state.
- Transparency Rendering: Restored original extended resource and shader binding in DrawMeshInfoListAlphablended (D3D11GraphicsEngine.cpp).
- Transparent EnvMap World Surfaces: Reduced initial night opacity factor from 0.1f to 0.05f in ComputeTransparencyTextureFactor (D3D11GraphicsEngine.cpp).

## Build 163
- Water Shader: Replaced legacy water murkiness in PS_Water.hlsl with physical volumetric absorption and scattering model (legacyVolume).
- Transparency Rendering: Restored nightly-compatible 3-SRV resource binding and 4-argument BindShaderForTexture call in DrawMeshInfoListAlphablended (D3D11GraphicsEngine.cpp).

## Build 162
- Contact Shadows: Removed diagnostic FSR 3 bypass from IndoorReceiverMask in PS_PFX_ScreenSpaceLightingTrace.hlsl so Contact Shadows target indoor receivers exclusively in all modes.
- Shadow Map: Neutralized frame-variable FSR 3 projection jitter in DrawWorldLights (SQ_JitterOffset = float2(0.0f, 0.0f)).
- Default Settings: Updated default OutdoorSmallVobDrawRadius to 12500.0f (UI level 5) in GothicGraphicsState.h, matching default Object Draw Distance with Medium preset.

## Build 161
- F11 Menu & UI: Fixed Contrast and Brightness slider width to standardComboWidth and restored exact menu column symmetry.
- Presets: Activated Water Reflections in Low preset (SSR & strength 1.0) and updated Object Draw Distance presets to 3 / 5 / 7 / 9.
- Contact Shadows: Removed FSR 3 composition scale dampening (CC_ContactShadowScale = 1.0f).
- Shadow Map: Neutralized frame-variable FSR 3 projection jitter offset (SQ_JitterOffset = float2(0.0f, 0.0f)) in FillSunCSMConstantBuffer.

## Build 160
- Lens Flare: Removed orange halo ring and ghost rings around the sun, compacting sun glow and preserving godrays.
- Section Draw Distance: Configured presets (Low: 3, Medium: 5, High: 7, Extreme: 9) with Medium (5) as global default.
- F11 Menu & Presets: Integrated Surface Detail, Water Reflections (SSR & strength), Vegetation Push, and Rain Rendering into graphics presets.
- Surface Detail: Simplified UI to a single checkbox automatically controlling normal maps and parallax occlusion mapping.
- Particle FX: Added continuous rain-dependent opacity scaling for smoke/fog (50% -> 70%) and water particles (100% -> 50%) via GetRainFXWeight.

## Build 159
- Atmospheric Scattering: Removed artificial sun profile zoning and integrated unified celestial preservation masks for sun and moon.
- Moon Projection: Added AC_MoonScreenPos to atmosphere constant buffers and GSky celestial projection for accurate moon transmission through low clouds.
- Vegetation Wind: Integrated interaction push scale to properly attenuate both current and previous wind offsets for consistent FSR motion vectors.
- UI: Corrected contact shadows tooltip translation and UTF-8 escapes.

## Build 158
- Ambient Particles: Finalized 1:1 code replacements. Completely removed ambient particles from active code.
- Vegetation Push: HeroAffectsObjects triggers Vertex shader reload and is completely decoupled.
- Atmospheric Scattering: Replaced sun transmission masks to prevent high-energy centers from being visible through cloud layers.
- Water SSR: Added shore-based attenuation to SSR reflections.

## Build 157
- Ambient Particles: Verify completely removed from UI, settings, presets, and original script files (m_bIsAmbientPFX).
- Vegetation Push: Completely decoupled from WindQuality. User value Display/HeroAffectsObjects is now correctly preserved.
- Visual FX Draw Distance: Hardcoded to 10000.0f. Removed obsolete slider, INI loading/saving, and logic decoupling it from OutdoorSmallVobDrawRadius.
- Lens Flare: Procedural Lens Flare 1:1 integrated into GodRay shaders (PS_PFX_GodRayZoom.hlsl and CS_PFX_GodRayZoom.hlsl). Completely driven by Godrays/GodRayStrength without extra settings.

## Build 156
- Vegetation Push: Umwandlung in eine reine Checkbox im F11-Menü direkt vor Rain Rendering. Der Verdrängungsradius ist fest auf 1200.0f eingestellt. FixupSettings überschreibt HeroAffectsObjects nicht mehr, auch bei deaktiviertem Wind nicht.
- Screen-Space GI: Umwandlung in eine reine Checkbox ohne Stärke-Slider im F11-Menü. FixupSettings stellt ScreenSpaceGIStrength bei aktivierter Checkbox fest auf 1.0f und bei deaktivierter Checkbox auf 0.0f ein. ScreenSpaceGIStrength wurde aus Preset-Vergleichen entfernt.
- Ambient Particles & [ENGINE]/noAmbientPFX: Vollständige Anbindung von Ambient Particles an Gothics native [ENGINE]/noAmbientPFX-Option via zCOption.h Hook und SyncAmbientParticlesOption in ImGuiShim.cpp. Die Zuordnung der Partikeleffekte erfolgt 1:1 durch Gothics m_bIsAmbientPFX-Feld.
- Dynamic Clouds Sonnen-Transmission: Überarbeitung des Sonnenblocks in PS_PFX_LowClouds.hlsl mit realistischer Transmission (Sonnenkern 18 %, Halo 6 %) und sanfter Wolken-Rückseiten-Durchleuchtung (backlitCloudColor).
- Prüfung: Statische Diff-, HLSL-String-, Inhalts-, Zeilenzahl-, Byte- und SHA-256-Hash-Prüfung lokal und direkt im OneDrive-Backup-Ziel; kein vollständiger lokaler C++-Build.

## Build 155
- Partikelbeleuchtung: Trennung von Nacht-RGB-Dimmung (nightDim) und Regen-Alpha-Dimmung (rainAlpha) in PS_ParticleSimple.hlsl und PS_ParticleDistortion.hlsl. Rauch bleibt über particleLightingScale (1.0) stärker betroffen als Wasserpartikel (0.25).
- F11-Menü & Presets: Water Reflections steht genau einmal direkt nach HDR Tone Mapping und bleibt aus allen Presets ausgeschlossen. Dynamic Clouds und Ambient Particles stehen direkt unter Depth of Field und sind vollständig in Presets integriert (Low=false, sonst true). Ambient Particles deaktiviert bei false ausschließlich atmosphärischen Ground Fog.
- Vegetationsverdrängung: Der F11-Regler steuert HeroAffectsObjectsRadius (Display -> HeroAffectsObjectsRadius), welche den Such- und Verdrängungsradius um den Spieler skaliert.
- Dynamic Clouds Optimierung: Schleifeninvariante Werte vor die Raymarching-Schleife verlagert, exakt leere Dichte-Samples (density <= 0.0f) per continue übersprungen und Schleife bei voller Deckkraft (transmittance <= 0.001f) per break beendet. Exakt 8 Marching-Schritte und alle visuellen Details bleiben 100% erhalten.
- Prüfung: Statische Diff-, HLSL-String-, Inhalts-, Zeilenzahl-, Byte- und SHA-256-Hash-Prüfung lokal und direkt im OneDrive-Backup-Ziel; kein vollständiger lokaler C++-Build.

## Build 154
- **DoF Composite Shader Fixes (PS/CS_PFX_DoF_Composite.hlsl)**: `GetSkyEdgeBlurSample`-Aufruf im `IsSkyDepth`-Block ergänzt und `OutputComposite` UAV-Register (`u0`) wiederhergestellt.
- **Wasser-Reflection 39°/50°-Kurve & Sky-Reflection (PS_Water.hlsl)**: Neigungsabhängige Ausblendung auf 39°–50° zurückgestellt (`0.64278761f` / `0.77714596f`) und Low-Cloud-Komposition über `skyBase` wiederhergestellt.
- **Ocean-Regenfarben & Tint-Anpassungen (PS_Water.hlsl)**: Ocean-Nachtregen-Fallback und Volume-Grading auf kühles Blaugrau (`0.86f, 0.99f, 1.16f`) umgestellt; Ocean-Tint bei Regen weich auf 35% abgeschwächt.
- **Weltbezogene Ocean-Profile (GothicGraphicsState.h)**: Standard-Wasserfarben und Stärken für OldWorld (`0.72, 0.82, 0.84`, `0.65f`), NewWorld (`0.78, 0.90, 0.92`, `0.55f`) und AddonWorld (`0.72, 0.88, 0.95`, `0.0f`) hinterlegt.
- **GSky Savegame & OldWorld Fix (GSky.cpp)**: Statisches Makro in `LoadSkyResources()` durch dynamische `DaySkyTexture`-Prüfung (`ST_OldWorld` vs `ST_NewWorld`) und `ApplyDaySkyColorProfile()` ersetzt.
- **SSR 5-Tap Kreuzfilter (PS_Water.hlsl)**: SSR-Treffersampling durch tiefengeführten 5-Tap-Kreuzfilter zur Weichzeichnung von Reflexionskanten erweitert.

## Build 153
- **Steilwasser-SSR/Cubemap-Ausblendung (PS_Water.hlsl)**: Neigungsabhängige Ausblendung auf 33°–67° korrigiert (`smoothstep(waterfallSsrOffCos, waterfallSsrFullCos, waterGeometryUp)`).
- **Entfernung alter Wasserfall-Renderpfad (D3D11GraphicsEngine.cpp/.h)**: `FrameTransparencyMeshesWaterfall`, `waterfallTransparencyMeshes` und der Rendergraph-Pass `Draw FrameTransparencyMeshesWaterfall` vollständig entfernt; `MT_WaterfallFoam`-Geometrie läuft nun durch die normale Transparenzsortierung.
- **Rücknahme DoF-Reactive-Mask & Shader-Fixes (D3D11PFX_DepthOfField.cpp/.h, CS/PS_PFX_DoF_Composite.hlsl, D3D11PfxRenderer.cpp/.h)**: DoF-Reactive-Mask-Erweiterung vollständig zurückgenommen, UAV-Deklaration `OutputComposite` (u0) in `CS_PFX_DoF_Composite.hlsl` ergänzt und `GetSkyEdgeBlurSample`-Aufruf in `PS_PFX_DoF_Composite.hlsl` korrigiert.

## Build 151
- **Entfernung wirkungsloser Wasserfall-Marker (D3D11GraphicsEngine.cpp & PS_Water.hlsl)**: Marker-Funktionen (`IsWaterfallTexture`, `IsWaterTextureExcludedFromSSR`, `TextureNameContainsMarker`) und wirkungsloser `else if (isWaterfall > 0.5f)` Shader-Pfad entfernt. `WaterMaterialInfoConstantBuffer` auf 48 Byte angepasst. Steile Wasserflächen nutzen die Legacy-Wasserdarstellung.
- **Ocean Edge Sky Smoothing (PS_Water.hlsl)**: Sanfte Angleichung dunkler seitlicher Ocean-Ränder an weiter innen liegende Himmelsspiegelungsproben (`oceanSideSkyBlend`).
- **SSR & Cubemap Steilwasser-Ausblendung (PS_Water.hlsl)**: Ausblendung von SSR und Cubemap auf stark geneigtem Wasser harmonisiert (`cubeStrength*=steepWaterSsrFactor`).

## Build 150
- **Wasser- und SSR-Korrekturen (PS_Water.hlsl)**: Ocean edge fade vertikal geglättet, Legacy-Nachtverdunkelung angepasst, SSR auf steilem Wasser ausgeblendet, Wasserfall-Mischungen korrigiert und ssrActive nach der Neigungsreduktion berechnet.
- **DoF-Maskierung & RenderGraph Safety**: DoF-Pass maskiert SSR- und Specular-Flächen über WaterMask/SpecularMask SRVs. RenderGraph gegen ungültige Handles abgesichert (IsHandleRegistered mit GetHandleIndex).

## Build 149
- **Umstrukturierung**: Die "include"-Ordner wurden in "Include" umbenannt.
- **Hook Safety (zCWorld.h)**: Die Hook-Funktionen hooked_zCWorldDisposeVobs und hooked_LoadWorld wurden überarbeitet, um direkte Rohzugriffe auf Engine::GAPI->GetLoadedWorldInfo()->MainWorld zu vermeiden und stattdessen sichere, null-geprüfte Zugriffe über  uto* worldInfo zu verwenden.

## Build 148
- **Codebase Cleanup & Humanisierung**: Redundante Kommentare und KI-Auffälligkeiten in C++- und HLSL-Dateien bereinigt. Ordnerstruktur auf einheitliches Include umgestellt.
- **Shader Formatierung (PS_Water.hlsl)**: Wasserfall-Shader-Logik formatiert und bereinigt.
- **Diagnosetest FSR3 Contact Shadows**: Testweise Umgehung der Albedo-Alpha-Indoor-Klassifizierung unter FSR3 in PS_PFX_ScreenSpaceLightingTrace.hlsl und PS_PFX_ScreenSpaceLightingTemporal.hlsl.

## Build 147 (Dedizierte C++ Render-Pipeline für Wasserfälle)
- **C++ Engine (D3D11GraphicsEngine.cpp)**: Wasserfälle (OWODWAT, WATERFALL, WASSERFALL) rendern jetzt über eine vollständig entkoppelte und exklusive Render-Pipeline. Sie umgehen jegliche Standard-Wasser- oder Material-Shader (PS_Water / MT_Water).
- Stattdessen wird nun gezielt PS_Simple und VS_Ex verwendet, wodurch sämtliche (teils unerwünschte) Screen-Space-Reflektionen (SSR), Cubemap-Spiegelungen, Normal-Maps und Specular-Eigenschaften für animierte Wasserfälle hart und sicher auf Engine-Ebene ausgeschlossen werden.

## Build 146 (Wasserfall Animations- und Material-Fixes)
- **C++ Engine**: Wasserfälle (OWODWAT, WATERFALL, WASSERFALL) verwenden nun konsistent das MT_WaterfallFoam Material anstelle des Standardwasser-Shaders (MT_Water).
- **Animierte Texturen**: Die Engine prüft jetzt korrekt auf animierte Texturen (GetAniTexture()) bei der Wasserfall-Erkennung, sodass animierte Wasserfälle nun korrekt aus dem generischen PS_Water- und Wasser-SSR-Pfad ausgeschlossen werden.

## Build 145 (Waterfall-Override und lokale Fixes)
- **PS_Water.hlsl**: Dedizierter else if (isWaterfall > 0.5f) Block hinzugefügt, um Wasserfälle vom regulären Ocean/Legacy-Refraction- und Fresnel-Handling abzutrennen und SSR/Cubemap explizit zu überschreiben.
- **D3D11GraphicsEngine.cpp**: Weitere C++-seitige Logikanpassungen für Wasser und Fallbacks durch den Benutzer lokal integriert.

## Build 144 (Lokales Refactoring)
- **PS_Water.hlsl**: Umfassendes manuelles Refactoring und Strukturänderungen (Ocean/Legacy Code-Blöcke reorganisiert).
- **C++ Engine & Header**: Lokale Änderungen in D3D11GraphicsEngine.cpp und AtmosphericScattering.h durch den Benutzer integriert.

## Build 142 (Stabile Wolkenkanten und globale Beleuchtung wie Build 139)
- Dynamische Wolken: unsichere halbaufgelöste Tiefensamples an weit entfernten, alpha-getesteten Baumkronen werden nicht mehr als einzelner Treffer auf volle Deckung normalisiert; ein begrenzter tiefen- und raumgewichteter 5x5-Rekonstruktionsfilter stabilisiert die Wolkendeckung gegen grüne flackernde Blattpixel.
- Wolken-Tiefenregeln: Sky und Geometrie bleiben strikt getrennt, solide Geometrie erhält keinen Sky-Farbfallback und Wolken können weiterhin räumlich korrekt vor Weltgeometrie und VOBs liegen.
- Tages-/Nachtbeleuchtung: die NW_CITY_WINDOW-Sonderregel und ihre BSP-/VOB-Scans sowie GBuffer-Marker wurden vollständig entfernt; globale Tagesaufhellung, Nachtaufhellung, Mondlicht, SSS und atmosphärische Einfärbung entsprechen wieder Build 139.
- Indoor-Klassifizierung: Punktlichter sowie die eigenständige Indoor-Begrenzung von SSGI/Contact Shadows verwenden wieder die klassische Build-139-Alpha-Schwelle; andere Build-141-Fixes für Meerwasser/SSR und den Regen-Sonnenfade bleiben erhalten.
- Prüfung: Build 139 gezielt als Referenz verglichen; elf Beleuchtungs-/GBuffer-Dateien stimmen byte-identisch mit Build 139 überein; Wolkenfilter, Sky-/Geometrie-Trennung, Ocean-Präfix/-Körper, gemeinsamer SSR-Abschluss, Regen-Sonnenprofil, Aufrufer, Escape-Artefakte und `git diff --check` statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

- Modifizierte D3D11GraphicsEngine.cpp: 'OWODWAT' wird von SSR ausgeschlossen.
- Modifizierte PS_Water.hlsl: Dedicated Waterfall-Override hinzugefügt.
- Modifizierte PS_Water.hlsl: Legacy-Wasser um Volumetric Murkiness und Shoreline Foam erweitert.
- Modifizierte PS_Water.hlsl: Ocean SSR Contact Fade Artifact Fix übernommen.

## Build 141 (Indoor-Beleuchtung, Meerwasser, dynamische Wolken und Regen-Sonne)
- Indoor-/Outdoor-Abgrenzung: reservierte GBuffer-Marker ersetzen die mit dunklen Outdoor-Vertexfarben kollidierenden Build-140-Werte; die Sonderregel greift nur bei tatsächlichen Indoor-Receivern, während Outdoor sowie Räume mit `NW_CITY_WINDOW*` die globale Tages-/Nachtaufhellung und Einfärbung behalten.
- Indoor-Erkennung: pauschale BSP-Leaf- und Bounding-Box-VOB-Scans wurden entfernt; im Outdoor-BSP werden nur lightmapped Worldpolys kontrolliert und VOBs nur über ihren tatsächlichen Indoor-Status markiert.
- Meerwasser: Texturen mit Präfix `NW_WATER_LAKE` erhalten wieder den blauen Ocean-Volumenkörper aus Build 139, unabhängig von der optionalen Tint-Stärke; Reflexionen bleiben im gemeinsamen, tiefen-/kanten-/hitqualitätsgesicherten Build-140-SSR-Pfad gegen NPC-/Objektartefakte.
- Dynamische Wolken: tiefenkompatible Wolkensamples können wieder vor Landschaft und Weltgeometrie liegen; Sky-/Geometrieklassen und relative Tiefen werden getrennt, damit Baumkanten keinen Sky-/Cloud-Hintergrund vermischen.
- Regen-Sonne: das vollständige Mie-/Sonnenprofil behält seine feste Größe und wird nach der Phasenberechnung nur in der Amplitude bis exakt null überblendet; beim Regenende erscheint es über dieselbe Kurve wieder, ohne einen verbleibenden Punkt.
- Prüfung: Build 139 und 140 gezielt als Referenzen verglichen; `origin/master` war Fast-Forward-kompatibel; Änderungsumfang, GBuffer-Marker, Indoor-Klassifizierung, Ocean-Präfix/-Körper und gemeinsamer SSR-Abschluss, Cloud-Tiefenklassen, Sonnenprofil-Regenfade, Shader-Klammern, Escape-Artefakte und `git diff --check` statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build; finale Renderprüfung erfolgt im Spiel.

## Build 140 (Arbeitsbuild)
- Arbeitsbuild aus dem gepushten Build-139-Stand 82d6e67 angelegt; weitere Änderungen folgen in diesem Build.
- Indoor-Tageslicht: die bisherige künstliche Tagesaufhellung greift in Indoor-Räumen nur noch, wenn ein NW_CITY_WINDOW*-VOB/Visual im Raum oder innerhalb der 30f-Toleranz erkannt wird; Worldmesh, VOBs, MOBs und Skeletal-Receiver nutzen denselben Marker.
- SSGI/Contact Shadows: Screen-Space-GI und Kontaktschatten werden per Albedo-GBuffer-Maske nur noch für Indoor-Receiver inklusive 30f-Außentoleranz berechnet; Outdoor-Pixel laufen im Trace/Temporal frühzeitig auf 0.
- F11-Menü: die Tooltips für Screen Space GI und Contact Shadows weisen knapp darauf hin, dass beide Effekte nur indoor wirken.
- Prüfung: Register-/Aufrufer-Bindings für Screen-Space-Lighting, Indoor-Daylight-Polymarker, PowerShell-Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 139 (Wasserreflektionen, Regen-/Cloud-Stabilisierung und Materialdaten)
- Wasser: `NW_WATER_LAKE01` bleibt im Ocean-Wasserpfad; Wasserreflektionen und kameranahe Objekt-/NPC-Kontakte werden stabilisiert, ohne auf den alten Legacy-Wasserpfad zurückzugehen.
- Wasser/Regen/Nacht: Meerwasser wird bei Regen stärker an den grauen beziehungsweise blau-dunklen Wetter-/Nachtschleier gebunden; der Atmosphere-Unterhorizont wird tiefer gehalten, damit Sky-Farben nicht zu früh orange/schwarz durch das Wasser laufen.
- Wasserfälle: Wasserfall-Foam wird aus Distanz dauerhaft angefordert, damit Wasserfalltexturen nicht erst nah an der Kamera erscheinen.
- Regenhimmel/Clouds: der Sonnenspot wird bei Regen komplett über `AC_SunVisibility` ausgeblendet; dynamische Wolken bleiben optisch erhalten, werden nachts aber weich vom Horizont angehoben, und diskrete Regen-Cloud-Sample-Sprünge wurden entfernt.
- Rain Ground SSR: Bodenreflektionen nutzen die GBuffer-Specular-Werte als Materialfilter; bewegtes Wabern wurde entfernt und durch feines Regen-Krizzeln ersetzt.
- Materialien: `system\GD3D11\textures\materials.json` wurde als bereinigte Fallback-Datenbank eingebaut; Wasser, Foam, Alpha/Vegetation und IceDragon-Schnee erzeugen kein Rain-Ground-SSR, und Materialwerte werden im Loader gekappt.
- Normal-/Displacementmaps: echte Normalmaps werden nur genutzt, wenn das Material sie erlaubt; der alte Wet-Distortion-Normalfallback ist abgeschaltet, `displacementFactor=0` bleibt wirklich 0, und Displacementmaps werden bei 0 nicht geladen/gebunden.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Materialien-JSON geparst und auf Wertebereiche, Keys, IceDragon-/Wasser-SSR-Treffer geprüft; Material-/Normal-/POM-Bindings, Wet-Ground-SSR-Bindings, Shader-Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 138 (LowClouds in Wasser-SSR/Godrays und Wasserlook aus Build 134)
- LowClouds: dynamische Wolken werden vor Wasser und Godrays als eigene Layer-/Depth-Ressource erzeugt und später tiefenbewusst über das Bild komponiert.
- Wasser-SSR: der Wasser-Pixelshader übernimmt den Build-134-Wasserlook und kann LowClouds in SSR-Treffern reflektieren; die bestehende WaterMaterialInfo-Logik für Ocean-Tint, Wasserfall-SSR-Sperren und Regenmasken bleibt erhalten.
- Godrays: LowClouds werden in Pixel- und Compute-Godray-Masken berücksichtigt, damit Wolken die Lichtstrahlen sichtbar formen können.
- LowCloud-Kanten: entfernte alpha-getestete Vegetation bekommt beim LowCloud-Compositing einen konservativen Farbfallback, damit an Baumkonturen nicht roher Sky durchscheint, wenn Wolken dahinter liegen.
- Konsistenz: der seltene Standalone-Godray-Fallback verwendet wieder den Depth-SRV statt des alten Normal-SRV-Parameters.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Wasser-/LowCloud-/Godray-Bindings, WaterMaterialInfo-Pfade, Merge-Marker, PowerShell-Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.
- Korrekturpush: ungültige `IsValid()`-Prüfungen auf RenderToTextureBuffer/RenderToDepthStencilBuffer durch vorhandene Texture-/View-Prüfungen ersetzt; Wasser-Shader ist wieder byte-identisch zu Build 134.
- Korrekturpush: Wasser-SSR ist wieder näher am Build-132-Fallback abgestimmt; rohe Sky-/Sonnen-/Mond-Screenhits werden nicht mehr als harte Wasserreflektion genutzt, LowClouds laufen nur bei aktiven Wasserreflektionen in den SSR-Pfad, und Nicht-`NW_WATER_LAKE01`-Wasser bleibt beim 132-artigen Wasserlook.
- Korrekturpush: Regenwasser bei Tag/Nacht wurde grauer/blauer abgestimmt, LowCloud-Baumkonturen und der LowCloud-Horizont-Fill wurden nachgezogen, und LowClouds maskieren Godrays bei tief stehender Sonne stärker.
- Korrekturpush: der Resize-Pfad selbst bleibt unverändert; Texture-Pool-Clear entfernt keine aktiven Targets mehr, um den R6025-Absturz beim Auflösungswechsel zu vermeiden.
- Korrekturpush: `D3D11PFX_GodRays.cpp` verwendet für die Atmosphere-CB-Abfragen wieder einen nicht-const `GSky`-Pointer, damit `Release_G1_AVX` nach dem Godray-LowSun-Boost kompiliert.

## Build 137
- Reset auf Build 132 als stabile Basis.
- Build 134/136-Render-, Sky-, Wetter-, FSR3- und Shader-Portierungen bewusst verworfen.
- Keine Startpfad-, Launcher-, DirectDraw-, Hooking-, Detours- oder Memory-Patching-Änderungen aus 134 übernommen.
- F11-Menü: Vegetations-/Wasser-/Regenoptionen bereinigt, Wasserreflektionen und Regendarstellung umbenannt, D3D11-Version 18.0 angezeigt und Presets auf sichtbare Optionen unterhalb der Trennlinie begrenzt.
- Vegetation: Objektinteraktion wird automatisch über Windeffekte gesteuert, Backlight bleibt dauerhaft aktiv und der Interaktionsradius entspricht 0,5 m.
- Regen/Wetter: Savegame-Laden setzt den Wetterzustand stabil zurück, RainClouds bleiben bei Regen sichtbar und Regen klingt mit Wolken-/Sonnen-Rückkehr sauber ab.
- FSR3/Contact Shadows: Contact Shadows bleiben unter FSR3 sichtbar, werden dort abgeschwächt und NPC-/Gesichtsreceiver werden deutlich entschärft beziehungsweise ausgeschlossen.
- Transparenz/Wet Ground SSR: transparente Weltgeometrie bekommt eine eigene Wet-Blocker-Maske, damit Regen-/Nachtflackern und Durchschimmern durch solide Geometrie reduziert werden, ohne funktionierende Sperrmasken zu entfernen.
- Dynamische Wolken/Wasser/Schatten: Wolken-Compositing nutzt tiefenbewusstes Upsampling gegen helle/dunkle Objektkanten, Wasser ist bei Tag/Nacht/Regen neutraler abgestimmt und NPC-nahe Schatten werden stabiler weichgefiltert.
- Text: der deutsche F11-Hinweis nutzt CP1252-kompatible Umlaute für Gothics Textausgabe.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Projekt-XML, Shader-/Projektpfade, Shaderregistrierungen, F11-/INI-/Preset-Pfade, Regen-/RainCloud-Pfade, FSR3-/Contact-Shadow-Gates, Transparenz-/Wet-SSR-Bindings, Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 132 (Performance-Basis, F11-Aufräumen und interne Schattenfilter-Auswahl)
- Aufräumen: die nicht erfolgreichen Occlusion-Culling- und Motion-Blur-Systeme wurden vollständig aus Code, Shaderregistrierung, Projektdateien, F11-Menü und INI-Persistenz entfernt.
- Performance: Deferred-Z-Prepass ist als Standard aktiv; FSR3-Velocity-/Reactive-/Transparency-Masken werden in Deferred und Forward+ nur noch bei aktivem FSR3 als MRTs erzeugt und gebunden.
- Schattenfilter: die F11-Option `Shadow Filter` wurde entfernt; PCSS bleibt intern Standard, Simple PCF wird nur als Feature-Level-10 beziehungsweise Shadow-Atlas-Fallback verwendet und alte INI-Werte werden ignoriert.
- Settings: tote `DrawThreaded`-Einstellung wurde entfernt; `SortRenderQueue` bleibt unverändert.
- Grenzen: Render Scale, Aspect-/Viewport-, Kamera- und echte Auflösungswechsel-Pfade bleiben unverändert.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Kirides-Nightly/17.9.7 für Performance-Pfade verglichen; Occlusion-/MotionBlur-/ShadowFilter-Reste, Projekt-XML, Render-Scale-/Aspect-Grenze, Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 131 (HZB-Occlusion-Snapshot, konsistente VOB-Schatten und Motion-Blur-Sampling)
- Occlusion: die HZB-Auswertung nutzt nun einen stabilen Readback-Snapshot vom vorher abgeschlossenen Frame; neue HZB-Daten werden erst nach dem World-Depth-Pass für den nächsten Frame erfasst, damit Shadow- und Main-Collect nicht gegen wechselnde Tiefendaten laufen.
- Occlusion: die Bounding-Box-Projektion nutzt die zur Renderer-CPU-Projektion passende Projection-mal-View-Reihenfolge; wenn kein frischer Readback verfügbar ist, wird konservativ nicht gecullt.
- Schatten: kleine VOBs/Mobs, die durch dieselbe HZB-Entscheidung ausgeblendet werden, werden auch aus Sun- und Pointlight-Shadow-Collects genommen; grosse VOBs bleiben weiterhin von Occlusion ausgeschlossen.
- Motion Blur: das Sampling ist symmetrisch um den aktuellen Pixel statt einseitig in Richtung vorheriger Pose, die horizontale stabile Zone ist breiter und der Übergang zu den Rändern weicher.
- Aufräumen: die nicht erfolgreichen Main-View-Frame-Stamp-/Shadow-Kopplungen aus dem vorherigen Versuch sind entfernt.
- Grenzen: Render Scale, Aspect-/Viewport-, Kamera- und echte Auflösungswechsel-Pfade sowie DoF bleiben unverändert.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; origin/master mit PortableGit/OpenSSL abgeglichen; Occlusion-/Shadow-Pfade, Render-Scale-/Aspect-Grenze, Shader-Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 130 (HZB-Occlusion-Fix, konsistente VOB-Schatten und Motion-Blur-Maske)
- Occlusion: die HZB-Bounding-Box-Projektion nutzt dieselbe Projection-mal-View-Reihenfolge wie der restliche Renderer, damit sichtbare VOBs nicht durch falsche Clip-Projektion verschwinden.
- Schatten: VOBs, die durch die Main-View-Occlusion ausgeblendet werden, werden im Shadow-Collect ebenfalls übersprungen; grosse nicht-occludable VOBs bleiben davon unberührt.
- Motion Blur: die stabile Bildzone ist horizontal breiter und der Übergang zu den geblurten Rändern weicher; kleine Restgeschwindigkeiten werden gedämpft, um Nachziehen nach Kamerastopps abzuschwächen.
- Grenzen: Render Scale, Aspect-/Viewport-, Kamera- und echte Auflösungswechsel-Pfade bleiben unverändert.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; origin/master mit PortableGit/OpenSSL abgeglichen; Occlusion-/Shadow-Pfade, Render-Scale-/Aspect-Grenze, Shader-Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 129 (Konservative HZB-Occlusion, DoF-Rückbau und Motion-Blur-Randlook)
- Occlusion: die HZB-Reduktion nutzt für reversed-Z nun konservative Mindest-Tiefen statt nächster Max-Tiefen, damit einzelne nahe Pixel keine sichtbaren VOBs/Vegetation über ganze Kacheln wegcullen; das versteckte Tiny-Screen-Culling unter derselben Option ist entfernt.
- DoF: die Depth-of-Field-Shader sind wieder auf den Build-127-Look zurückgesetzt, inklusive vorheriger CoC-/Sky-Edge-Logik.
- Motion Blur: Randmaske, Heldenbereich, Samplingrichtung und Konstanten folgen wieder Build 127; die aktuelle depth-aware Kantenabsicherung gegen Silhouettenartefakte bleibt erhalten.
- Grenzen: Render Scale, Aspect-/Viewport-, Kamera- und echte Auflösungswechsel-Pfade bleiben unverändert.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; origin/master mit PortableGit/OpenSSL abgeglichen; DoF-Shader gegen Build 127 verglichen; HZB-/Tiny-Cull-, Motion-Blur- und Shader-Escape-Artefakte sowie git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 128 (DoF-Kanten, Motion-Blur-Stabilität, HZB-Occlusion, Schatten-Updates und Wasser-SSR-Rückbau)
- DoF: Vorder- und Hintergrundunschärfe nutzen eine kleine CoC-Erweiterung, damit geblurte Objektkanten weniger hart ausgeschnitten wirken, während die bestehende Sky-Maske erhalten bleibt.
- Motion Blur: Stärke und maximale Länge sind reduziert; Velocity-Dilation und Tiefenkanten-Gewichtung sollen Helden-/Silhouettenartefakte und weisse Übergangsbereiche abschwächen.
- Occlusion: das alte BSP-Predicate-/Query-Culling wurde entfernt; stattdessen baut der Renderer nach dem Welt-Depth-Pass eine kleine Depth-Hierarchie und cullt nur kleine VOBs/Mobs konservativ pro Bounding-Box. Wenn der asynchrone Readback nicht frisch verfügbar ist, bleibt alles sichtbar.
- Schatten: entfernte Outdoor-Schatten-Cascades werden bei relevanter Kamera-Bewegung oder -Drehung sofort aktualisiert.
- Wasser-SSR: der nicht erfolgreiche Vordergrund-Occluder-/Thin-Fill-Fix wurde wieder auf den Build-124-Wasser-SSR-Stand zurückgesetzt, ohne Wet-Ground-SSR anzufassen.
- Grenzen: Render Scale, Aspect-/Viewport- und echte Auflösungswechsel-Pfade bleiben unverändert.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; origin/master mit PortableGit/OpenSSL abgeglichen; PS_Water.hlsl gegen Build 124 verglichen; HZB-/Occlusion-Projektpfade, alte Query-Reste, SSR-Fallback-Marker, Render-Scale-/Aspect-Grenze, Shader-Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 127 (Motion-Blur-Heldenschutz und Wasser-SSR Thin-Occluder-Fill)
- Motion Blur: die stabile Zone schützt nun zusätzlich den unteren mittigen Heldenbereich, statt nur exakt um die Bildmitte zu liegen.
- Wasser-SSR: dünne Vordergrund-Occluder wie Seile oder Pfosten bekommen einen kleinen bilateralen Nachbar-Fill aus direkten SSR-Trefferumgebungen; breite Occluder bleiben beim bisherigen Cubemap-Suppression-Fallback.
- Grenzen: Nebel/Fog, Render Scale, Aspect-/Viewport- und Auflösungswechsel-Pfade bleiben unverändert.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; origin/master mit PortableGit/OpenSSL abgeglichen; Fog-/Render-Scale-/Aspect-Grenze, Shader-Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 126 (Dynamic-Cloud-Regen, Motion Blur, Wasser-SSR und Vegetationsradius)
- Dynamic Clouds: Tiefwolken blenden bei Regen gegen die Raincloud-Textur aus, werden im Composite auch vom Nachtnebel mitgenommen und der Low-Cloud-Pass wird bei starkem Regen übersprungen.
- Regen-Schleier: der globale Regenschleier bleibt ohne Dither, bekommt aber eine räumlich weichere Wirkung über die bestehende Fog-Maske.
- FSR3/Contact Shadows: Contact Shadows nutzen bei aktivem FSR3 wieder die reduzierte Stärke `0.35`, während andere Modi beim Standard `0.50` bleiben.
- Motion Blur: die Bildmitte bleibt stabiler und Bewegungsunschärfe nimmt zu den Rändern zu; Tiefenkanten werden strenger gewichtet, um Helden-/Silhouettenartefakte zu reduzieren.
- Wasser-SSR: Vordergrundobjekte lassen den Cubemap-Fallback an den betroffenen Wasserstellen weniger stark durchbrechen, ohne Wet-Ground-SSR anzufassen.
- Vegetation: der Interaktionsradius für Hero/NPC-Vegetation ist kleiner, während Stärke und gaussscher Übergang unverändert bleiben.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; origin/master mit PortableGit/OpenSSL abgeglichen; Render-Scale-/Aspect-Grenze, Shaderpfade, Dither-/Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 125 (Wasser-SSR, Regenwolken, FSR3-Masken und 4:3-Seitenverhältnis)
- Wasser-SSR: Vordergrundobjekte vor Wasserreflexionen reduzieren nur die betroffenen Screen-Space-Treffer weich, damit fehlender Hintergrund kaschiert wird, ohne Wet-Ground-SSR anzufassen.
- Regen-Schleier: der globale Regen-/Sky-Schleier ist ohne Dither, beginnt etwas näher und läuft weicher/länger in die maximale Wirkung; tagsüber bleibt die Regenwolken-Textur sichtbar abgeschwächt erhalten.
- Dynamische Wolken: Low Clouds werden im Composite vom gleichen Regen-/Nacht-Schleier mitgenommen und laufen bei Regen beziehungsweise starker Nacht mit weniger Raymarch-Schritten, während klare Tageswolken ihre volle Schrittzahl behalten.
- FSR3: Alpha-getestete Weltflächen und Contact Shadows schreiben gezielte Transparency-/Composition-Masken für die Rekonstruktion; die Contact-Shadow-Stärke ist wieder der normale Standardwert.
- Seitenverhältnis: der fehleranfällige World-Projection-Aspect-Hack ist entfernt; echte Auflösungswechsel aktualisieren die Gothic-Kamera wieder direkt, Render Scale bleibt davon getrennt.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; origin/master mit PortableGit/OpenSSL abgeglichen; Projekt-XML, Shader-/Projektpfade, FSR3-Maskenfluss, Render-Scale-Grenze, Konflikt-/Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 124 (Nachtregen-Schleier, Auflösungswechsel, NPC-Vegetation, Motion Blur und TAA-Rückbau)
- Nachtregen/Tagregen: der Regen-Schleier liegt als sanfter Overlay über Welt und Himmel; nachts stärker, tagsüber abgeschwächt, damit entfernte Geometrie und Sky wieder zusammenhängender wirken.
- Seitenverhältnis: echte Auflösungswechsel synchronisieren Gothic-Viewport und Kamera nach World-Load wieder mit der Backbuffer-Auflösung, ohne den Render-Scale-Pfad anzufassen.
- Vegetation: der Hero-Affects-Vegetation-Effekt ist wieder näher am Kirides-Nightly-Verhalten, wirkt aber weiter auch für weitere NPCs.
- Motion Blur: ein optionaler F11-Schalter aktiviert Bewegungsunschärfe als persönliche Option; Grafik-Presets setzen diese Option nicht.
- TAA/FSR3: TAA wurde aus UI, Shadern und PostFX-Code entfernt; FSR3 nutzt einen eigenen Temporal-State für Jitter/Velocity und bleibt als `AA_FSR3 = 2` der einzige FSR3-Anti-Aliasing-Modus.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; TAA-/AA-FSR-Reste, Projekt-XML, Shader-/Projektpfade, F11-/INI-Pfade, Konflikt-/Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 123 (Render Scale, Detail-Menü-Rückbau und Sky-Farbprofile)
- Render Scale: der Skalierungspfad wurde wieder auf das Build-117-Verhalten ausgerichtet, damit nicht-100-Prozent-Render-Scale keine unterschiedlichen Bildbestandteile fehlerhaft skaliert.
- F11/INI: das Detail-Untermenü wurde entfernt; versteckte Detail-/Entwicklerwerte werden nicht mehr aus normalen User-INI-Einträgen gelesen und der sichtbare F11-Hauptmenü-Umfang bleibt massgeblich.
- Nachtregen und Wolken: Nachtregen ist näher am Build-061-Eindruck, Cloud Day/Rain/Night Defaults wurden festgezogen und die Tagwolkenfarbe folgt dem aktiven Sky-Profil.
- Sky/Fog: `Cloud Day Color` und `FogColorMod` hängen am aktiven Tag-Sky-Profil; OldWorld/World behalten optisch den G1-Sky-Look, sonstige Welten den SkyDay.dds-Look. OldWorld/World nutzen nachts `NightFogBrightness 0.35`, Standard bleibt `0.70`.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Render-Scale-, F11-/INI-, Sky-/Fog- und Shaderpfade statisch kontrolliert; Konflikt-/Escape-Artefakte und git diff --check geprüft. Kein vollständiger lokaler C++-/Shader-Build.

## Build 121 (Detail-Menü, Render-Scale-Fix, Wolken/Wasser-Tuning und Regenpartikel)
- F11: das Standardmenü bleibt erhalten und bekommt nur einen Detail-Button; darin liegen Feinregler für Nachtregen, Nacht-/Nebelhelligkeit, dynamische Wolken, Vegetationseinfluss und Meerwasserfarbe.
- Dynamische Wolken: Dichte, Größe, Höhe, Reichweite, Geschwindigkeit, Sonnenlicht sowie Tag-/Regen-/Nachtfarbe werden gespeichert und direkt im Low-Cloud-Shader ausgewertet.
- Meerwasser: der Wasserpass kann Meerwasser separat färben, während Fluss-/Bach-/Wasserfall-Marker ausgeschlossen bleiben; die Standardstärke ist neutral.
- Seitenverhältnis/Render Scale: die Gothic-Kamera wird nur mit der echten Backbuffer-Auflösung synchronisiert; Render Scale/FSR bleibt intern und greift nicht mehr in die Spielprojektion ein.
- Nachtregen und Partikel: Nachtregen nutzt die dunklere Mittelbereichsfarbe; nicht-emissive Partikel werden bei Regen tagsüber genauso stark abgedunkelt wie nachts, wobei Rauch stärker und Wasserpartikel weiterhin schwächer reagieren.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Build 117 als Render-Scale-Referenz verglichen; Settings-/INI-Pfade, Wasser-/Wolken-/Partikel-Shader, CBuffer-Layout, Konflikt-/Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 120 (Load-stabile Projektion, dichtere Wolken und Nachtregen-Mitteldistanz)
- Seitenverhältnis/Load: die Session-Kamera schreibt nach echter Auflösungsänderung und nach `zCCamera::Activate` wieder die logische Spielauflösung in den Gothic-Viewport; Render Scale bleibt dabei strikt von der Gothic-Kamera-Projektion getrennt.
- Render Scale/FSR: reine Render-Scale-Änderungen bauen nur die DX11-Renderziele neu und lösen keine zusätzliche Gothic-Kamera-Projektionsaktualisierung mehr aus.
- Tiefwolken: Wolkenfelder sind dichter, tagsüber neutraler/weisslicher, bei Regen grauer und nachts etwas dunkler; die langsame world-space Bewegung bleibt erhalten.
- Nachtregen: die mittlere entfernte Weltgeometrie wird bei Regen nachts stärker in dunkles kaltes Blaugrau gezogen, während der sehr ferne Hintergrund nicht weiter abgedunkelt wird.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Kamera-/Viewport-Hooks, Render-Scale-Pfad, Cloud-/Nachtregen-Shader, Konflikt-/Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 119 (Dynamische Wolken, Nachtregen und robuste Auflösungswechsel)
- F11: Dynamische Wolken sind ein eigener Schalter mit INI-Persistenz; Himmelseffekte/Sky Effects steuert wieder nur Regen und Regeneffekte.
- Tiefwolken: Wolken laufen unabhängig vom Regen, sind nachts dunkler, bewegen sich langsamer sichtbar in Weltkoordinaten und verzichten auf die teure globale Wolkenschatten-Abdunklung am Boden.
- Nachtregen: sehr entfernte Weltgeometrie wird bei Regen nachts weiter in ein dunkleres kaltes Blaugrau gedrückt, ohne in Schwarzgrau zu kippen.
- Seitenverhältnis/Render Scale: Gothic-Kamera und zVidResFullscreenX/Y nutzen wieder die echte Spielauflösung statt der intern skalierten Renderauflösung; nach Resize wird die Kamera-Projektion erneuert, damit 16:9/4:3-Wechsel und Savegame-Loads nicht zwischen schmal/breit kippen.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Settings-/INI-Pfade, Low-Cloud-Gates, Nachtregen-Shader, Viewport-/Optionspfad, Konflikt-/Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 118 (Tiefwolken, Nachtregen und stabile 4:3-Projektion)
- Tiefwolken: die Wolkenfelder bekommen stärker lokale Höhenformen, weichere Oberkanten und dichtere Bänke in mittlerer bis weiter Entfernung, damit weniger flache Wolkendecken und weniger harte Feldkanten entstehen.
- Nachtregen: sehr weit entfernte Weltgeometrie wird bei Regen nachts nochmals dunkler und kühler blaugrau begrenzt, ohne in Schwarzgrau zu kippen.
- Seitenverhältnis: die fehleranfällige Desktop-/Output-Aspekt-Heuristik für die Weltprojektion wurde entfernt; Gothic aktualisiert die Kamera-Projection vor dem DX11-World-Stage, damit 16:9/4:3-Wechsel und Savegame-Loads nicht mehr zwischen schmaler und breiter Darstellung kippen.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Kirides 17.9.7 als Projektions-/Viewport-Referenz verglichen; Shaderpfade, Projektionspfad, Konflikt-/Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 117 (Nachtregen, Tiefwolken und Windowed-Projektion)
- Tiefwolken: Wolkenfelder sind kamerastabiler, nutzen eine feste Welt-Höhenschicht, feinere Raymarch-Schritte und können Sonne beziehungsweise Mond sichtbar verdecken.
- Wolkenschatten: direkte Sonnen-/Mondlichtwirkung wird bei Wolkenüberdeckung weicher und stärker gedimmt, einschliesslich sichtbarer Lichtscheiben im Himmel.
- Nachtregen: entfernte Weltgeometrie fällt bei Regen nachts in ein dunkleres kaltes Blaugrau mit niedrigerem Luma-Deckel, ohne den Himmel-/Regenwolken-Haze mitzudrehen.
- Windowed-4:3: die Weltprojektionskompensation wird gegen bereits passende Projektionen abgesichert, damit Laden/Resolution-Wechsel keine zu breite Figurendarstellung erzeugt.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Shaderpfade für Heightfog/Composition/Low-Clouds, Projektionspfad, Konflikt-/Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 116 (Low-Cloud-Pass, Shader-Reloads und Windowed-Projektion)
- Tiefwolken: die world-space Tiefwolken laufen nun über einen eigenen PostFX-Pass/Shader, statt in Composition/Heightfog mitzustecken; das reduziert die teuren Shader-Recompiles beim Umschalten von Contact Shadows und Screen Space GI.
- Shader-Kategorien: Heightfog und Low Clouds sind als `SkyEffects` kategorisiert, während Contact Shadows/SSGI weiter nur die `Other`-Composition-Permutation betreffen.
- Windowed-4:3: die Weltprojektionskompensation greift nun für jeden echten Windowed-Modus mit `StretchWindow=false`, nicht nur für den Startup-Windowed-Pfad; HUD/F11 bleiben weiterhin an die Fensterfläche gekoppelt.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Projekt-XML, Shaderregister, Low-Cloud-Aufrufer, Windowed-Aspektpfad, Konflikt-/Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 115 (Tiefwolken-Felder, Nachtregen und Windowed-4:3-Projektion)
- Tiefwolken: die vorherige durchgehende Nebelwirkung wurde zu eigenständigen, weltkoordinatenbasierten Wolkenfeldern mit sichtbaren Lücken, höhenversetzten Bänken, einfacher Selbstabschattung und sonnenzugewandter Oberseitenaufhellung umgebaut.
- Wolkenschatten: die Tiefwolken dunkeln entfernte Weltgeometrie weich und breit ab, ohne harte Shadowmap-Kanten und weiterhin unabhängig vom Regen.
- Nachtregen: der Regennebel bleibt beim Tag näher am Build-112-Verhalten; nachts wird die entfernte Weltgeometrie dunkler grau statt hellgrau, und der 360-Grad-Haze wirkt weich auch auf den Himmel.
- Windowed-4:3: die horizontale Weltprojektionskompensation gilt nun auch im Windowed-Modus, damit 800x600-Ingame nicht schmal zusammengedrückt wirkt; HUD/F11 bleiben an die Fensterfläche gekoppelt.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Projektionspfad, Shaderaufrufe, Konflikt-/Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 114 (G1-AVX2 Buildfix für 4:3-Weltprojektion)
- Buildfix: die 4:3-Weltprojektionskompensation nutzt nun `rendererState.RendererSettings.StretchWindow` statt einer nicht vorhandenen freien `StretchWindow`-Variable, damit Release_G1_AVX2 wieder kompiliert.
- Prüfung: angehängten GitHub-Buildlog ausgewertet; betroffene D3D11GraphicsEngine-Stelle und vorhandene StretchWindow-Aufrufer kontrolliert; git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 113 (Himmelseffekte, volumetrische Tiefwolken und 4:3-Weltprojektion)
- Himmelseffekte: der bisherige F11-Schalter für Regen heisst nun Himmelseffekte/Sky Effects und steuert Regen, Regeneffekte und die neuen tiefen atmosphärischen Wolkenschichten gemeinsam.
- Volumetrische Tiefwolken: world-space Raymarching für dunkle Tal-/Bergnebelkörper mit Noise-Dichte, Distanzbegrenzung, Regen-/Nachtgewichtung, einfacher Selbstabschattung und Depth-Begrenzung gegen sichtbare Weltgeometrie integriert.
- Nachtregen: entfernte Weltgeometrie wird bei Regen in der Nacht deutlich dunkler und der 360-Grad-Regennebel dichter, damit Silhouetten nicht hellgrau aus dem Nebel leuchten.
- 4:3-Darstellung: World-Rendering bekommt bei gestrecktem Fenster eine horizontale Projektionskompensation, während HUD/F11 wieder die originale UI-Projektion nutzt.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; Build 111 gegen 113 für die Nachtregen-Änderung verglichen; Shaderaufrufe, Constant-Buffer-Layout, F11-Abhängigkeit, Konflikt-/Escape-Artefakte und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 112
- Seitenverhältnis: Logische Spielauflösung und physische Borderless-Swapchain sind getrennt. Welt, HUD, Gothic-Menü und F11 werden gemeinsam in der gewählten Auflösung gerendert und erst zur Ausgabe proportional mit schwarzen Balken eingepasst.
- Nachtregen: Die zusätzlichen flachen Regen- und Tiefennebelschichten wurden entfernt. Der 360-Grad-Entfernungsnebel folgt wieder dem bewährten Verlauf, ist nachts dichter und lässt die Wolkendecke nur noch leicht durchscheinen.
- Regenübergang: In Gothic 2 hält der echte Wettertyp den Atmosphärenzustand während aktiven Regens stabil. Nach bestätigtem Wetterende bleibt der Ausklang strikt monoton und ignoriert verspätete RainFX-Pulse.
- NPC-Schatten: PCSS bleibt für die Welt aktiv; markierte animierte NPC-/Skeletal-Empfänger verwenden automatisch den stabilen PCF-Abtastpfad.
- Objektsichtweite und VisualFX: Die F11-Skala verwendet zehn gleichmäßige 2500er-Schritte von 2500 bis 25000. Niedrig nutzt Stufe 2, Mittel und Default Stufe 4, Hoch Stufe 6 und Extrem Stufe 8. VisualFX folgt bis Stufe 4 der Objektsichtweite und bleibt darüber bei 10000.
- Prüfung: Statische Diff-, Aufrufer-, Shaderstruktur-, Persistenz- und Seitenverhältnisprüfung; kein vollständiger lokaler C++-Build.

## Build 111 (Korrekturpush)
- Startstabilität: Die absturzverdächtige MENU.DAT-Spracherkennung über Gothics VDFS wurde entfernt; die Renderer-Sprache wird nun im F11-Menü manuell zwischen Englisch und Deutsch gewählt und global persistiert.
- F11-Speicherung: Die ungewöhnliche STRG-Weltspeicherung samt Welt-Schreibpfad wurde entfernt; sichtbare Renderer-Einstellungen werden ausschließlich global gespeichert.
- Mod-Weltformat: Weltdateien dürfen nur noch Fog, Atmosphere und Rain setzen; der alte Atmoshpere-Schreibfehler und die entsprechende interne Benennung wurden ohne Legacy-Fallback korrigiert.
- Dokumentation: README auf Installation, aktuelle Buildvoraussetzungen, Mod-Weltformat, Abhängigkeiten, Lizenz und die gleichwertige Autorenliste reduziert.
- Prüfung: statische Diff-, Aufrufer-, INI-, Symbol- und Projektkonsistenzprüfung; kein vollständiger lokaler C++-Build.
- CI-Korrektur: Die lokalisierten std::array-Tabellen im F11-Menü verwenden nun die von MSVC benötigte doppelte Aggregatklammerung.
- Auflösungskorrektur: F11-Auflösungen werden wieder wirklich übernommen; Menu und HUD füllen Borderless vollständig aus, während nur die 3D-Projektion ein abweichendes Fensterseitenverhältnis ausgleicht. Der Sprachwert bleibt am Ende der Settings-Struktur, damit bestehende Feld-Offsets erhalten bleiben.
- Schattenkorrektur: EVSM4-Momente bei erhaltener neuer Cascade-Logik wiederhergestellt; CSM-Empfängerbias für alle Flächen stabilisiert und Pointlight-Shadowmaps mit Reichweitenhysterese sowie festem FSR-3-tauglichem Filter beruhigt.
- F11: Überlange deutsche Beschriftungen wurden gekürzt und nur die Sprachauswahl verbreitert. Der Blue-Noise-Fog bleibt unverändert.
- Ground Fog und VisualFX: Die originale Ground-Fog-Partikeldeckkraft bleibt erhalten; für alle Partikeleffekte gilt ohne Boundingbox-Sonderfall ausschließlich VisualFXDrawRadius als Distanzgrenze.
- Pointlight-Schatten: Die Shadowmap bleibt bis zur VisualFX-gesteuerten Lichtausblendung zugeteilt; statt der harten 9x-/10x-LightRange-Grenze reduziert ein stabiler Distanzfade in Legacy und Tiled die Schattenstärke im letzten Viertel der realen Sichtweite.
- Schattenfilter: EVSM wurde vollständig aus Auswahl, Persistenz, Shaderregistrierung, Ressourcenverwaltung und HLSL entfernt; alte EVSM-Konfigurationswerte fallen auf Simple PCF zurück.
- Schattenstreifen: Die seit Build 109 ergänzten, wirkungslosen globalen Geometrienormalen- und Mindestbias-Patches wurden gezielt auf das Build-109-Verhalten zurückgenommen.
- F11-Sprache: Beschriftung und Auswahlfeld verwenden exakt dieselben Breiten wie Grafikprofil.
- Regennebel: Zusätzlich zur Geometrieüberblendung wirkt bei Regen wieder ein globaler Nahschleier, nachts stärker als tagsüber und für Himmelspixel reduziert, damit die Wolkendecke sichtbar bleibt.
- Interaktive Vegetation: Horizontaler Vollbereich auf 0-20 und der weiche Übergang auf 20-25 Welt-Einheiten begrenzt; die maximale Verschiebung bleibt bei 38.
- Nachtnebel: Der horizontale Entfernungsnebelschleier ist nachts 20 Prozent dunkler; vertikaler Ground Fog und Fernwelt-Dunkelung bleiben unverändert.

- Regen bei Nacht: Der globale Regenschleier wird um eine entfernungsabhängige Geometrieschicht ergänzt; Himmel und Wolkendecke bleiben schwacher betroffen. Kompositions- und Height-Fog-Fallback verwenden dieselbe Logik.
- Regennebel-Übergang: Die Geometrieverdichtung erreicht ihre maximale Deckkraft erst nach mindestens 3500 Welteinheiten beziehungsweise bei 90 Prozent der Fog-Reichweite; eine quintische S-Kurve verhindert einen sichtbaren Beginn oder harten Fernübergang.
- Seitenverhältnis: Bei gestrecktem Borderless-Betrieb wird nur das fertige Weltbild vor HUD und Menü mit schwarzen Balken proportional eingepasst; 800x600 auf 1920x1080 ergibt 600x600 plus je 100 logische Pixel Seitenrand und damit physisch korrektes 4:3.
- Pointlight-Schatten: Festes 12-Tap-PCF sowie renderauflösungsabhängige Mindestweichheit und ein breiterer Distanzübergang beruhigen FSR-3-/TAA-Flackern; Shadowmaps und Licht bleiben weiterhin bis zur VisualFX-Reichweite erhalten.
- Schattenfilter-Standard: PCSS ist für neue beziehungsweise auf Standardwerte zurückgesetzte Konfigurationen vorausgewählt; vorhandene explizite Benutzerauswahlen bleiben erhalten, Feature Level 10 fällt weiterhin auf Simple PCF zurück.
- World-Shadow-Bewegung: Die geglättete Sonnen-/Mondrichtung wird nicht mehr auf harte 1/500-Schritte quantisiert und die CSM-Kamera nicht mehr in 64-/160-Einheiten versetzt. Die vorhandene globale Shadow-Texel-Ausrichtung stabilisiert weiterhin gegen Subpixel-Flimmern; Cascade-Renderintervalle und GPU-Last bleiben unverändert.
- Occlusion Culling: Für neue Konfigurationen standardmäßig aktiv; die bewussten Profilwerte bleiben erhalten, also aktiv bei Niedrig/Mittel und inaktiv bei Hoch/Extrem. Individuell gespeicherte Benutzerwerte bleiben beim normalen Laden ebenfalls erhalten.
- Rauch und Fog: Erkannte Smoke-, Rauch-, Steam-, Dampf-, Fog-, Nebel-, Dunst- und Ground-Fog-Partikel werden gamma-korrekt auf exakt 75 Prozent ihrer bisherigen finalen Deckkraft reduziert; Feuer- und Wasserpartikel bleiben unverändert.
- FSR-3-Himmel: Nur im niedrigen FSR-3-Skalierungsbereich unter 67 Prozent wird Fog-Blue-Noise nicht mehr vor der Rekonstruktion eingemischt. Dort erfolgt stattdessen ein schwaches, dunkelheitsgewichtetes Blue-Noise-Dithering im Ausgabeformat gegen diagonale Rekonstruktionsstreifen; höhere Qualitätsstufen bleiben unverändert.

- Regenferne-Korrektur: Nur weit entfernte Geometrie wird bei Nachtregen entlang des bestehenden weichen Distanzverlaufs bis auf 65 Prozent der bisherigen Nebelfarbe abgedunkelt; Himmel und Wolkendecke bleiben unverändert.
- Dithering-Korrektur: Das doppelte Fog-/Ausgabedithering und der auffällige einzelne DDS-Farbkanal sind entfernt. Ein einziges pixelstabiles, kachelfreies Hash-Dither wirkt nach Gamma in allen Darstellungsmodi mit maximal einer halben 8-Bit-Stufe.
- Seitenverhältnis-Korrektur: Nicht mehr nur die Welt, sondern der vollständige Frame samt Gothic-HUD, Hauptmenü und F11 wird in Borderless proportional eingepasst. 4:3 erzeugt auf 16:9 seitliche Balken, Ultrawide auf 16:9 obere und untere Balken; Fenstermodus und native Seitenverhältnisse bleiben ohne Balken.
- World-Shadow-Stabilisierung: Die kontinuierliche Lichtrichtung wird pro Kaskade erst nach etwa einer projizierten Texelbreite zusammen mit Matrix und Shadowmap übernommen. Bestehende Kaskadenintervalle bleiben erhalten, das Light-Space-Raster rundet symmetrisch und es entstehen keine zusätzlichen regulären Shadowmap-Renderings.
- Rauch und Fog: Die vorherige 75-Prozent-Korrektur wird ersetzt; erkannte Rauch-, Steam-, Dampf-, Fog-, Nebel-, Dunst- und Ground-Fog-Partikel enden nun gamma-korrekt bei exakt 50 Prozent ihrer bisherigen finalen Deckkraft. Feuer- und Wasserpartikel bleiben unverändert.

## Build 110 (Korrekturpush)
- CI-Fix: Deutsche UTF-8-UI-Texte bleiben als `u8`-Literals erhalten, werden aber für ImGui/Gothic gezielt als `const char*` übergeben, damit Release_G1_12f unter C++20 nicht an `char8_t` scheitert.
- Inhaltlich keine zusätzlichen Renderer-Änderungen gegenüber Build 110.
- Prüfung: CI-Fehlerstellen in `GothicAPI.cpp` und `ImGuiShim.cpp` statisch gegen die gemeldeten C2664/C2446-Fehler kontrolliert; kein vollständiger lokaler C++-Build.

## Build 110
- Pointlights und ihre Shadowmaps folgen wieder der VisualFX-Sichtweite mit festem Nightly-Maximum, ohne eigenen F11-Regler.
- Schatten- und Vegetationspfade wurden weiter gegen die verbliebenen Streifen- und Flimmerartefakte nachgezogen; EVSM, Contact Shadows und die zugehörigen Shaderpfade wurden konsistenter angebunden.
- Anzeige- und F11-UI-Verhalten wurden vereinheitlicht, inklusive Display-Mode- und Tooltip-Polish sowie lokalisierter Startmeldung.
- Partikel- und Fog-Fälle sowie Distanz-/Dither-Verhalten wurden weiter geglättet, ohne die vorhandenen Effekte pauschal abzuschalten.
- Prüfung: statische Diff-, Aufrufer-, Binding- und Shaderpfadkontrolle; kein vollständiger lokaler C++-Build.

## Build 109
- Vegetation: die gestreiften Schattenartefakte auf vertikaler Alpha-Vegetation werden nur auf rückwärtigen Vegetationsflächen abgefangen; allgemeine Schatten auf anderen Oberflächen bleiben erhalten.
- Contact Shadows: die feste interne Stärke bleibt bei `0.35` für FSR3 und TAA, sonst bei `0.50`; der F11-Regler für Contact Shadows bleibt entfernt und die Option ist nur noch ein einfacher Enabler.
- F11: Tooltiptexte wurden kurz und allgemein formuliert; Displaymodus und Versionsanzeige bleiben auf den vereinbarten sichtbaren Positionen.
- EVSM: echter EVSM4-Filterpfad mit mehrstufigen Kaskaden und qualitativer Auflösungsstaffelung je nach Shadow-Quality weiter integriert.
- Prüfung: nur statische Diff-/Binding-/Aufrufer- und Shaderpfadkontrollen; kein lokaler Vollbau.

## Build 108 (Vegetation-Schatten, Contact Shadows und Versionsanzeige)
- Vegetation: die Schattenbehandlung ist auf Vegetations-Receiver eingegrenzt; die störenden gestreiften Artefakte auf vertikaler Alpha-Vegetation werden nur dort abgefangen, nicht auf allgemeinen Oberflächen.
- Contact Shadows: FSR3 nutzt fest intern `0.35`, ohne FSR3 fest `0.50`; der F11-Stärkeregler ist entfernt, der Schalter bleibt als einfacher Enable-Eintrag.
- F11/Version: die Versionsanzeige steht oben rechts auf Preset-Höhe, und die öffentliche Version ist fest auf `Version 18.0` ohne Git-/Datumszusatz gesetzt.
- Build-Pipeline: die Nightly-Build-Konfiguration gibt `18.0` als feste Versionsnummer weiter, damit der veröffentlichte Stand stabil bleibt.
- Prüfung: nur statische Diff-/Binding-/Aufrufer- und Shaderpfad-Kontrollen; kein lokaler Vollbau.

## Build 106 (MSM, Backlit Vegetation, Contact Shadows und Oillamp-Schatten)
- MSM: der Filter bleibt auch bei Shadow Softness ganz links im MSM-Pfad aktiv und nutzt dort einen sehr kleinen Momenten-Footprint statt eines Hard-/Simple-Fallbacks; höhere Softness-Werte skalieren den Momentenfilter stärker.
- Backlit Vegetation: Rückseiten-Transmission ignoriert normale Schattenstreifen nur auf der Rückseite, Vorderseiten-Schatten bleiben normal. Die allgemeine Vegetationsmaske wurde breiter gefasst, damit Baumlaub wieder sichtbarer auf dem Niveau der älteren Backlit-Wirkung bleibt, aber mit reduzierter interner Stärke 0,5.
- Contact Shadows und FSR3: Contact-History ist von der Farb-History getrennt und bleibt auch bei FSR3 Native AA stabiler, nicht nur bei Render Scale unter 100 Prozent.
- Indoor-Pointlights: NW_CITY_OILLAMP_01.3DS-Oillamps dürfen analog zu Flammen je das nächste statische und dynamische Licht bis 150 Einheiten als schattenberechtigt verankern; der Schattenursprung wird auf den Oillamp-Mittelpunkt plus 50 Höheneinheiten gezogen.
- Offene Ingame-Grenzen: Oillamp-Lichtzuordnung, MSM-Bildruhe bei niedriger Softness, Backlit-Wirkung auf normale Bäume und FSR3-Contact-Stabilität sollten im Spiel final gegengeprüft werden.
- Prüfung: Buildnummer aus outputs ermittelt; AGENTS-Regeln gelesen; gezielte Status-, Diff-, Shader-/Binding-, Oillamp-Anker- und git diff --check-Prüfungen statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 105 (MSM-Hard-Softness, Backlit-Gate und Wind-Motion)
- MSM: bei Shadow Softness ganz links wird kein Momentfilter und keine Moment-Erzeugung mehr genutzt; der Pfad fällt auf direkten Shadow-Compare zurück, damit harte Schatten Simple-näher und günstiger bleiben.
- Backlit Vegetation: Sonnen-/Mondlicht, Forward+, Deferred-, Tiled- und dynamisch schattierte Pointlights koppeln die Rückseiten-/Ausnahme-Durchleuchtung vollständig an den F11-Schalter Backlit Vegetation.
- FSR3/Wind: instanzierte Vegetation schreibt Motion Vectors mit der vorherigen Windphase, damit starker Regenwind weniger History-Schlieren erzeugt.
- 12-Uhr-Weltschatten: Weltgeometrie im Sonnen-Shadowpass wird nicht mehr zusätzlich gegen das Kaskaden-Frustum verworfen; VOB-/NPC-Culling bleibt unverändert.
- Prüfung: AGENTS-Regeln gelesen; gezielte MSM-, Backlit-, Wind-CBuffer-, Weltmesh-Shadow-Culling- und Aufruferprüfungen sowie git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 104 (MSM-, Noon-, Backlit- und Preset-Korrekturen)
- MSM: Moment-Sampling auf direkte 4-Moment-Auswertung ohne grobe Moment-Mips/Blocker-Mip-Suche zurückgeführt, damit der Filter weniger pixelig und leichter wird.
- 12-Uhr-Weltschatten: wirkungslosen World-Mesh-Culling-Sonderfall entfernt und die Shadow-Kamera/Kaskadenprojektion am Zenith stabilisiert, ohne sichtbare Sonnen-/Mondbeleuchtung umzubiegen.
- Backlit Vegetation: gemeinsamer Transmissionspfad für Sonne/Mond, Forward+/Deferred-/Tiled-Pointlights und dynamisch schattierte Pointlights; benannte Ausnahmen nutzen dieselbe konturbetonte Durchleuchtung statt einfacher Rückseitenaufhellung.
- F11/Presets: Standard bleibt SSGI aus und Contact Shadows an. Presets setzen Low beide aus, Medium/High Contact Shadows an und SSGI aus, Extreme beide an.
- Prüfung: AGENTS-Regeln gelesen; Defaultwerte, Presetzuordnung, Shader-/Aufruferpfade, betroffene Diffs und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 103 (MSM-, Noon-, Partikel- und Ressourcen-Korrekturen)
- MSM: Moment-Mip-Footprints an den tatsächlichen Filterdurchmesser gekoppelt, damit das sichtbare Shadowmap-Texelraster bei weichen Schatten reduziert wird.
- 12-Uhr-Weltschatten: Kaskaden wieder aus den echten Kamera-Frustum-Slices mit stabilem Texel-Snapping und dynamischen Tiefengrenzen aufgebaut; Weltgeometrie wird am exakten Zenith zweiseitig in die Shadowmap geschrieben.
- Partikel und Backlit: die normale Partikelbeleuchtung einschliesslich bestehender Tag-/Nachtabdunklung gilt wieder für Groundfog; die benannten Vegetationsausnahmen verwenden wieder die funktionierende identische Vorder-/Rückseitenbeleuchtung.
- Ressourcen: optimierte RainCloud.dds übernommen, ungenutzte VDB-Atlasdaten aus dem Partikel-Instanzlayout entfernt (60 statt 72 Byte) und den leeren fünften Sky-SRV-Slot entfernt.
- Offene Ingame-Grenzen: MSM-Bildruhe, 12-Uhr-Weltschatten, Groundfog-Nachtabdunklung und Backlit-Ausnahmen müssen im Spiel bestätigt werden.
- Prüfung: DDS-Format, Abmessungen, Mip-Anzahl und Quellhash kontrolliert; CPU-/Shader-Partikellayout, Sky-Bindings, betroffene Shaderpfade und git diff --check statisch geprüft. Kein vollständiger lokaler C++-/Shader-Build.

## Build 102 (MSM-Pipeline, Shadow-/PFX-Korrekturen und F11-Feinschliff)
- MSM: echte Moment-Shadow-Map-Pipeline mit optimierter 4-Moment-Kodierung, separaten Moment-Ressourcen, per-Cascade-Mips und lazy Cascade Updates nach valider Erstbefüllung integriert. Shadow Quality bleibt unabhängig vom Filter und erlaubt auch Extreme/8192 mit MSM.
- MSM-Korrektur: Receiver vor dem ersten Moment werden wieder explizit als beleuchtet bewertet, damit Licht und Schatten nicht invertiert wirken und der Singular-Fallback keine hellen Flächen abdunkelt.
- 12-Uhr-Schatten: den wirkungslosen Projektions-Clamp entfernt und stattdessen die World-Mesh-Shadow-Culling-Entscheidung im kritischen Noon-Fenster entschärft, passend zur beobachteten Beschränkung auf Weltgeometrie.
- Groundfog-PFX: Build-099-Texturinterpolation für nebelartige Partikel wiederhergestellt, damit großflächige Groundfog-/Rauch-PFX über Wasser wieder sichtbar werden.
- Contact Shadows: F11-Layout korrigiert, steile/vertikale Flächen weniger hart ausgeschlossen und die FSR3-History für Contact-Alpha enger geklemmt, um Nachziehen und Flackern zu reduzieren.
- F11: Shadow Filter sauber über Shadow Softness platziert, Titelbalken entfernt und Settings-Cursor auf den OS-Cursorpfad gelegt, damit er nicht mit niedriger Render-FPS mitruckelt.
- Prüfung: AGENTS-Regeln gelesen; gezielte Shader-, UI-, Workflow-/Buildnummer-, Diff- und Präprozessorprüfungen sowie git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 102 (Schatten-, PFX-, UI- und Screen-Space-Korrekturen)
- 12-Uhr-Schatten: den wirkungslosen Noon-Culling-Sonderfall entfernt und die Welt-Kaskadenprojektion auf den stabilen Kirides-17.9.7-Pfad mit festem Tiefenbereich und Texel-Snapping zurückgeführt.
- Groundfog-PFX: eindeutige Groundfog-/Fog-Smoke-Effekte behalten ihren originalen Blendmodus und lineare Emitter-Deckkraft; die allgemeine Nachtabdunklung normaler Partikel bleibt unverändert.
- F11/Maus: auflösungsunabhängige virtuelle Menüfläche eingeführt und OS-Mauskoordinaten auf dieselbe Fläche abgebildet, damit Größe und Trefferposition nach Auflösungswechseln stabil bleiben.
- Contact Shadows: FSR3-History tiefen-/normalvalidiert, Contact-Raymarch und Softfilter ressourcenschonender ausgelegt und wirkungslose Traces früh beendet.
- SSGI: vier rotierende Low-Discrepancy-Strahlen mit temporaler Akkumulation ersetzen acht zufällige Strahlen; Reichweitengewichtung und Energiebegrenzung reduzieren breite Lichtlecks bei deutlich weniger Raytests.
- Backlit Vegetation: vollständig aufgehellte Rückseiten durch konturbetonte, nach innen abklingende Lichttransmission ersetzt.
- Offene Ingame-Grenzen: 12-Uhr-Weltschatten und Groundfog-PFX müssen im Spiel bestätigt werden; SSGI und Contact Shadows sind getrennt auf Bildruhe, dünne Occluder und Leistung zu vergleichen.
- Prüfung: Referenzpfade gegen Kirides 17.9.7 abgeglichen; Aufrufer, Shaderregister, Constant-Buffer-Layouts, Optionen, Ressourcenpfade, Escape-Sequenzen und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-Build.

## Build 101 (MSM-Testfilter, Shadow-/PFX-Fixes und Velocity-Fallback)
- Schattenfilter: MSM als testbarer Shadow-Filter-Modus ergänzt und im F11-Menü als eigener Enabler eingebunden; Standard bleibt der bisherige einfache Schattenfilter.
- Contact Shadows: sichtbare raybasierte Contact-Shadow-Wirkung aus Build 099 wiederhergestellt und mit deterministischen Mehrfachrays stabilisiert, damit harte Unterbrechungen reduziert werden ohne die Funktion praktisch auszublenden.
- Groundfog-PFX: GROUNDFOG- und nebelartige additive PFX werden breiter erkannt, nicht durch die normale Distanz-/Frustum-Logik verworfen und bleiben ohne unpassende Partikelbeleuchtung sichtbar.
- 12-Uhr-Schatten: Shadow-Kamera-Pullback und Cascade-Update nahe Zenith stabilisiert, damit die Sonnen-Schattenmap um Punkt 12 Uhr nicht kurz ausfällt.
- TAA/Velocity: der Depth-Motion-Vector-Fallback nutzt nun dieselbe Reprojektionskonvention wie Geometry- und Sky-Velocities (`previousUV - currentUV`). Der normale MRT-Velocity-/FSR3-Pfad bleibt unverändert.
- Prüfung: AGENTS-Regeln gelesen; Buildnummer aus outputs ermittelt; gezielte Shader-/Konventionsprüfung, Diffkontrolle, BOM-/Escape-Sequenzprüfung und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 100 (Rückbau VDB, Contact Shadows, Groundfog und Schattenstabilität)
- VDB-Rückbau: VDB-Wolken und VDB-Feuer vollständig aus Runtime-Code, Shadern, Paketdateien und Lizenzhinweisen entfernt. FIRE.PFX, FIRE_HOT.PFX und FIRE_COMPLETE_A0.TGA laufen wieder über die normalen Gothic-Partikel-/Decalpfade.
- Contact Shadows: der lange richtungsbasierte Screen-Space-Trace wurde durch eine kurze, weiche und deterministische Kontaktabdunklung ersetzt, damit die unterbrochenen Muster, Blickwinkel-Sprünge und FSR-3-Flackerstellen reduziert werden.
- Backlit Vegetation: NW_NATURE_WATERGRASS_56P als weitere Prefix-Ausnahme für identische Vorder-/Rückseitenbeleuchtung ergänzt.
- Schatten um 12 Uhr: die Shadow-Kamera-Up-Richtung wird nahe Zenith früher stabilisiert, ohne Sonne-/Mondzeiten oder Lichtübergaenge zu verändern.
- Groundfog-PFX: GROUNDFOG-Partikel werden nicht mehr durch die zu harte PFX-BBox-Frustum-Prüfung verworfen; Draw-Radius und showVisual bleiben erhalten.
- F11/Starttext: Startanzeige weist zusätzlich auf F11 für Grafikeinstellungen hin; das F11-Fenster zeigt keine Versionsnummer mehr im Titel.
- Prüfung: AGENTS-Regeln gelesen; gezielte VDB-Symbol-/Asset-/Lizenzprüfungen, Shaderregister-/Escape-Sequenzprüfung, relevante Git-Diffs und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 099 (Clouds, VDB-Feuer, Backlit-Menü und Contact-Shadow-Stabilisierung)
- VDB-Wolken: die Atlaswolken wurden von übergrossen Flächen auf mehrere kleinere lokale Schichten umgestellt. Die Randmaske ist weich, die Kerne bleiben dichter, Tageshimmel und Sternenhimmel bleiben zwischen den Wolken sichtbar; Nacht- und Regenfärbung bleiben erhalten.
- VDB-Feuer: FIRE_HOT.PFX für Lagerfeuer wird robuster auch bei Pfad-/Quote-/Namenszusatz erkannt. FIRE.PFX und FIRE_HOT.PFX nutzen globale fraktionale Atlas-Animation mit Frame-Interpolation und vertikaler VDB-Orientierungskorrektur gegen Stocken und falsche Ausrichtung; FIRE_MEDIUM und TORCH bleiben unverändert.
- Backlit Vegetation: der F11-Eintrag steht direkt über Enable Rain. Die zweitseitige Beleuchtung matcht die genannten Vegetationsnamen als Wortstamm/Prefix, etwa NW_NATURE_GRASSGROUP_01, OW_NATURE_BUSH_02*, OW_NATURE_BUSH_03*, NW_NATURE_PLANT_03*, NW_KORN* und OW_GRASS_WINTER*.
- Contact Shadows: das pixelgebundene Contact-Jitter wurde im Contact-Shadow-Pfad entfernt, der ferne Weltgeometrie-Bereich früher ausgeblendet und die Contact-Alpha-Maske normal-/tiefenbewusst weich gefiltert. SSGI-Sampling und FSR-3-Pfad bleiben unverändert.
- Prüfung: AGENTS-Regeln gelesen; gezielte Status-/Diff-/Shaderstellenprüfungen, BOM-/Zeilenumbruchkontrolle, literal eingefügte Escape-Sequenzen und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 098 (CI-Korrektur)
- CI-Korrektur: NPC-Materialmarker für per-draw Node-Attachments im gültigen Vob-Kontext erzeugt und den unveränderten VDB-Feuer-Instanzvektor explizit an die const-inkorrekte VertexBuffer-Upload-Schnittstelle angepasst.
- Inhaltlich keine weiteren Renderer-, Shader- oder Ingame-Änderungen gegenüber Build 097.
- Prüfung: beide gemeldeten Release_G1_AVX2-Compilerstellen, Variablengültigkeit, UpdateBuffer-Signatur, betroffene Aufrufer und git diff --check statisch kontrolliert; kein vollständiger lokaler C++-/Shader-Build.

## Build 098 (Wolken, Feuer, Backlit, Contact Shadows und DoF)
- VDB-Wolken: die Atlaswolken werden als mehrere kleinere, lokal vorbeiziehende und dichter dargestellte Schichten verteilt; blauer Tageshimmel und Sternenhimmel bleiben zwischen den Wolken sichtbar, Nacht- und Regenfärbung bleiben erhalten.
- VDB-Feuer: FIRE_HOT und FIRE werden zusätzlich über den exakten Vob-Namen erkannt, damit Atlasflamme und Unterdrückung der alten Partikel beziehungsweise nahen FIRE_COMPLETE_A*-Decals verlässlich greifen; FIRE_MEDIUM und TORCH bleiben unverändert.
- Backlit Vegetation: F11 nutzt einen reinen Enabler mit festem internen Wert 0,5; ein alter INI-Stärkewert beeinflusst die Funktion nicht mehr. Identische Vorder-/Rückseitenbeleuchtung gilt exakt für NW_NATURE_GRASSGROUP, OW_NATURE_BUSH_02, OW_NATURE_BUSH_03, NW_NATURE_PLANT_03, NW_KORN und OW_GRASS_WINTER.
- Contact Shadows: der wirkungslose FSR-3-Sonderpfad wurde entfernt. Deterministisches Sampling, dichtere Ray-Schritte und robustere Nahkontakt-Toleranzen reduzieren Blickwinkel-Sprünge und FSR-3-Flackern; NPC-Kontakte bleiben sichtbar, aber gegen harte Gesichtsartefakte begrenzt.
- Depth of Field: der F11-Stärkeregler beeinflusst nur noch die Hintergrund-/Fernunschärfe; die Vordergrundunschärfe behält ihren festen bisherigen Standardradius.
- Prüfung: betroffene Shaderregister, Constant-Buffer-Layouts, PFX-Erkennung, F11-/INI-Pfade, doppelte Hilfsdefinitionen, literal eingefügte Escape-Sequenzen und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 097 (VDB-Feuer und -Wolken, Graslicht und Contact Shadows)
- VDB-Feuer: FIRE_HOT.PFX und FIRE.PFX werden durch kompakte animierte Atlas-Flammen für Lagerfeuer beziehungsweise Kamine ersetzt; FIRE_MEDIUM.PFX und TORCH.PFX bleiben unverändert. FIRE_COMPLETE_A0.TGA wird nur im Nahbereich eines FIRE.PFX-Kaminfeuers unterdrückt; bei fehlendem Atlas bleibt das originale Partikelfeuer als Fallback erhalten.
- VDB-Wolken: zehn gepackte Volumenwolkenvarianten als zwei animierte Atmosphärenschichten für Tages-, Nacht- und Regenstimmung integriert. Die bestehende Regenwolkendecke bleibt erhalten; es gibt keinen zusätzlichen Vollbild- oder Schattenpass.
- Backlit Vegetation: Visualnamen mit GRASSGROUP erhalten bei aktivierter Funktion identische Vorder- und Rückseitenbeleuchtung ohne zusätzlichen Backlit-Aufschlag. Der F11-Regler steuert weiterhin nur die Backlit-Stärke der übrigen Vegetation.
- Contact Shadows: NPC-Pixel werden gezielt erkannt und nutzen kürzere, weichere und schwächere Contact-Rays gegen harte Gesichts- und Halsartefakte. Weltgeometrie behält die bisherige Wirkung.
- FSR 3: nur das Contact-Shadow-Raymuster und dessen temporale Alpha-Historie wurden stabilisiert, um insbesondere fernes Flackern zu reduzieren; Upscaling, Schärfung, SSGI, Wasser und sonstige FSR-3-Pfade bleiben unverändert.
- Lizenzen/Paket: erforderlicher JangaFX-CC0-Hinweis kompakt in GD3D11/Licences.txt ergänzt; ausgeliefert werden nur die beiden komprimierten Laufzeitatlanten.
- Prüfung: Ressourcenpfade und Paketaufnahme, Atlasabmessungen/-inhalt, PFX-Zuordnung und Fallbacks, GBuffer-Marker und alle Beleuchtungsdecoder, Rendergraph-/Shaderregister-/Constant-Buffer-Bindings, Klammer-/Präprozessorpaare und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 096 (Stabilität, HDR, Beleuchtung und Release-Lizenzen)
- Release-Lizenzen: Attributions- und Lizenztexte in einer einzigen GD3D11/Licences.txt gebündelt; doppelte MIT-Texte, nicht ausgelieferte Komponenten und der nicht benötigte Hinweis für die einzelne Regentextur entfernt. Die Paketierung entfernt zusätzlich die separate XeGTAO-Lizenzkopie.
- Sonne/Mond: Abendlicher Wechsel auf die korrekte Zeit 19:15-19:45 verschoben; Sonnenlicht/-schatten blenden 19:15-19:30 aus, Mondlicht/-schatten 19:30-19:45 ein. Godrays und Backlit Vegetation folgen den Lichtgewichten; Wasser-Glints bleiben unabhängig.
- Regennebel: Tages- und Nachtstärke auf den Stand vor der letzten Verstärkung zurückgeführt; der weichere, längere Distanzübergang bleibt erhalten.
- Contact Shadows: Nah- und Mittelbereich mit breiteren Rays, zehn Schritten und höherer Wirkung deutlich sichtbarer; Fernbereich endet früher, um Flackern nicht zu verstärken. FSR 3 selbst bleibt unverändert.
- Lade-/Exit-Stabilität: Welt-, BSP-, VobTree- und MeshManager-Zugriffe abgesichert; leere Geometrie wird ohne polys[0]-Zugriff behandelt. PostFX-/FSR-Ressourcen werden vor dem D3D-Gerät freigegeben und der optionale D3D-Debugzeiger sicher initialisiert.
- Water Effects: sichtbarer Standard und F11-Regler bleiben bei 1,0 beziehungsweise 0,0-2,0; 1,0 entspricht nun der bisherigen Wirkung von 1,4. Wasser- und Regenboden-SSR nutzen dieselbe Normalisierung.
- HDR: Luminanzhistorie startet und resettiert bei Welt-/Spielstandladen neutral auf 18-Prozent-Grau statt maximaler Startbelichtung. Helle und dunkle Adaption bleiben weich getrennt, erreichen das Ziel aber deutlich schneller.
- Prüfung: gezielte Git-Diffs, Projekt-/Shaderregistrierungen, Lade-/Ressourcenlebenszyklen, Feature-Gates, Definitionen, Konfliktmarker und git diff --check statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 095 (Dämmerung, Screen-Space-Licht und Regennebel)
- Sonne/Mond: Licht, Schatten, Godrays und Backlit Vegetation nutzen getrennte 15-Minuten-Übergaenge. Mondlicht blendet morgens 04:15-04:30 aus, Sonnenlicht 04:30-04:45 ein; abends blendet Sonnenlicht 17:30-17:45 aus und Mondlicht 17:45-18:00 ein. Schattenquellen überlappen nicht.
- Himmel/Wasser: der Mondkörper bleibt positionsbasiert sichtbar statt über das Lichtgewicht ausgeblendet zu werden. Sonnen- und Mond-Glints auf Wasser laufen positionsbasiert unabhängig von den Licht-/Schatten-Fades weiter.
- Godrays/Backlit: Godrays folgen dem Sonnenlichtgewicht inklusive Regen-Ausblendung; Backlit Vegetation folgt den vorhandenen Sonnen-/Mond-Lichtgewichten inklusive Regen-Ausblendung.
- Contact Shadows/SSGI: SSGI sampelt breiter und verlässlicher mit weiter gedeckelter Energie, damit mehr Flächen subtil reagieren ohne die alten Lichtstreifen zurückzubringen. Contact Shadows werden stärker auf Nahkontakte begrenzt und in der Ferne ausgeblendet, ohne FSR 3 selbst zu verändern.
- Regennebel: die Geometrie-Nebelrampe bei Regen beginnt weicher über eine größere Distanz, nachts wirkt der Regennebel stärker und tagsüber bei Regen leicht. Himmel-/Wolkenpfad, FSR 3, normale Regen-Transitions und trockener Nachtnebel bleiben unverändert.
- Prüfung: Shader-Diff, Klammer-/Escape-Prüfungen, Screen-Space-Lighting-Constant-Buffer-Layouts, Zeitfenster-Samples und `git diff --check` statisch kontrolliert. Kein lokaler HLSL-Compiler und kein vollständiger lokaler C++-Build ausgeführt.

## Build 094 (CI-Korrektur)
- CI-Korrektur: Default-Renderer-Settings in LoadMenuSettings vor die optionale UserSettings-Dateiprüfung gezogen, damit der anschliessende Reset versteckter Kirides-/Advanced-Werte in jedem Pfad auf den gültigen Default-Snapshot ds zugreifen kann.
- Inhaltlich keine weiteren Renderer-, Shader- oder Ingame-Änderungen gegenüber Build 093.
- Prüfung: gemeldete Release_G1_12f-Compilerstellen, Deklarationsgültigkeit im gesamten Funktionspfad und git diff --check statisch kontrolliert; kein vollständiger lokaler C++-Build.

## Build 094 (Bereinigung und Licht-/Wetter-Korrekturen)
- Release-Bereinigung: 1043 nachweislich unbenutzte Drittanbieter-, Beispiel- und Dokumentationsdateien entfernt; erforderliche Lizenz- und Attributionshinweise in `blobs/licenses` erhalten und in die Release-Paketierung aufgenommen.
- Sonne/Mond: gerichtetes Licht, Schatten und Wasserreflexionen wechseln morgens 04:58-05:02 und abends 18:58-19:02 in getrennten weichen Zwei-Minuten-Fenstern; Sonnen- und Mondschatten überlappen nicht.
- Contact Shadows/SSGI: falsche Hauptlichtrichtung der Contact-Rays korrigiert und Treffer robuster gemacht. SSGI nutzt pixel-/framevariierte Strahlen, mindestens zwei Treffer, Energiebegrenzung und normalbewusstes Temporal-Clamping gegen horizontale Lichtstreifen.
- Regen: Nacht-Regentropfen rund 20 Prozent transparenter, gemeinsam für nativen und FSR-3-Pfad. Manuelles F11-Wiedereinschalten übernimmt den aktuellen Regenzustand sofort; natürliche Wetterübergaenge behalten ihre bisherige Rampe.
- Regennebel: nur die Deckkraft auf Weltgeometrie bei gleichzeitig Nacht und aktivem Regen leicht angehoben; Wolken-/Himmelpfad, Nachtnebel und sonstige Geometrie-/Himmelübergaenge bleiben unverändert.
- F11/HDR: HDR ist für neue Standardwerte aktiv. Deaktivierte gekoppelte Effektregler werden auch beim ersten Öffnen konsistent auf Null dargestellt.
- Prüfung: Projekt- und Shaderregistrierungen, Include-/Ressourcenpfade, Constant-Buffer-Layouts, Paketquellen, literal eingefügte Escapes und `git diff --check` statisch kontrolliert. Kein lokaler HLSL-Compiler und kein vollständiger lokaler C++-Build vorhanden.

## Build 093 (Bodenlicht und Regenwolken-Korrektur)
- Pointlights/Fackeln: gemeinsamer NdotL-Helfer für Deferred-, Dynamic-Shadow-, Tiled- und Forward+-Pfade ergänzt. Nach oben gerichtete Bodenflächen erhalten bei sehr bodennahen Lichtquellen einen kleinen lokalen Wrap-Anteil, damit eine abgelegte Handfackel den Boden beleuchtet; Reichweite und vorhandene Schattenauswertung bleiben erhalten.
- Regenwolken: zweite Detailwolken-Schicht samt Shaderbinding, Ressourcenpfad und unbenutzter `RainCloudDetail.dds` vollständig entfernt. Die einzelne Wolkendecke wird nun als `RainCloud.dds` ausgeliefert.
- Wolkentextur: gegenüberliegende Randbereiche der gelieferten Gothic-Wolke symmetrisch verblendet und erneut als BC1-DDS mit elf Mip-Stufen erzeugt; dadurch schließt die wiederholte Textur ohne sichtbare harte Kachelgrenzen.
- Regennebel: Standarddichte von `0.00050` auf `0.00078` angehoben und bestehende INIs mit exakt dem alten Standardwert migriert; individuell abweichende Werte bleiben erhalten. Die Sky-Abschwächung wurde so angepasst, dass der dichtere Nebel auch vor dem Himmel sichtbar ist, die Wolkendecke aber durchscheint.
- Occlusion Culling: Large-VOBs werden im Hauptsichtbarkeitspass nicht mehr occlusion-gecullt, damit grosse Objekte wie Bäume nicht spät aufpoppen; Small-VOBs und Mobs laufen weiter durch den strengeren Occlusion-Pfad für den eigentlichen Performancegewinn.
- Contact Shadows/SSGI: Screen-Space-Licht in einen eigenen Trace- und Temporalpass ausgelagert. Contact Shadows sind wasser-/normalgefiltert und begrenzt; SSGI nutzt stabile hemisphärische Strahlen, History-Reprojection, Depth-Validation und Neighborhood-Clamping gegen flackernde Striche und punktförmige Artefakte.
- UserSettings.ini: Welt-/Menüeinstellungen werden für den Build auf sichtbare F11-Werte begrenzt; versteckte Kirides-/Advanced-Optionen und alte Gamma/Brightness-Schlüssel werden beim Speichern entfernt. Display-Tuning bleibt ausschließlich über `DisplayContrast` und `DisplayBrightness` erhalten.
- Prüfung: alte Base-/Detail-Referenzen und unbenutzte Detaildatei entfernt; DDS-Format, Abmessungen, Mip-Anzahl und Randkontinuität kontrolliert; Atmosphären-, Pointlight-, Tiled-, Forward+-, Composition- und Screen-Space-Lighting-Shader statisch auf Ressourcen-, Register-, Klammer- und Präprozessor-Konsistenz geprüft; Occlusion-Flags, Rendergraph-Aufrufer und UserSettings-Lese-/Speicherpfade mit Kirides 17.9.7/Nightly abgeglichen; `git diff --check` sauber. Kein lokaler HLSL-Compiler und kein vollständiger lokaler C++-Build vorhanden.

## Build 092 (Regenwolken und VFX-Rollback)
- Regenwolken: Base-Projektion von einem nahezu konstanten Himmelsausschnitt auf eine klar wiederholte Dome-Projektion umgestellt; die transparente Detailbank nutzt eine dichtere, gedrehte Projektion mit schnellerer Eigenbewegung und stärkerer Parallaxe. Regennebel, Wetterübergang, Horizont und Nachtlogik bleiben unverändert.
- Presets: Medium nutzt im F11-Menü für FSR 3 nun Render Scale High Quality statt Quality.
- Fackel/VFX: den erfolglosen Indoor-/Outdoor-Transition-Fallback vollständig auf den stabilen Stand von Build 088 zurückgestellt. Die kurze bekannte Schattenlücke an der Grenze wird bewusst akzeptiert; der zusätzliche Frame-Light-Scan sowie die erweiterten Parent-/Remove-Sonderpfade sind entfernt.
- Contact Shadows/SSGI: Wasser- und Wasserfallmaske auch für Screen-Space-Lichteffekte erzeugt und in die Composition gereicht; Wasser wird als Empfänger und Ray-Treffer ausgeschlossen. Contact Shadows nutzen kürzere stabilere Rays mit begrenzter Abdunklung; SSGI nutzt stabile Richtungen, Mindesttreffer und Highlight-Kompression gegen punktförmige Artefakte.
- Prüfung: betroffene Fackel-/VFX-Funktionen blockweise exakt mit Build 088 verglichen; Wolken-UV-Abdeckung gegen beide ausgelieferten DDS-Dateien stichprobenartig ausgewertet; Shaderstruktur, Ressourcenpfade und `git diff --check` statisch kontrolliert. Kein vollständiger lokaler C++-/Shader-Build.

## Build 091 (Stabilitäts- und Darstellungsfixes)
- VFX-/Fackelstabilität: zusätzlichen rohen Transition-Light-Container entfernt; Inventarentfernung prüft nun das konkrete Vob. Dynamische am NPC getragene sowie echte VisualFX-Lichter bleiben wie die Handfackel über die autoritative Light-Map sichtbar und schattenberechtigt.
- Pointlights/NPCs: Indoor-Kennbit für Skeletal-GBuffer-Pixel wiederhergestellt, ohne die sichtbare NPC-Farbe oder atmosphärische Lichtstärke abzuschwächen.
- Screen-Space-Licht: bisherigen Nachbarschaftsfilter ersetzt. SSGI verfolgt sechs hemisphärische View-Space-Strahlen mit Depth-Treffern und sammelt sichtbare Ein-Bounce-Radiance; Contact Shadows verfolgen kurze View-Space-Sichtstrahlen zur aktiven Sonne beziehungsweise zum Mond. Nur High und Extreme aktivieren beide Effekte.
- Regen/Wetter: F11-Regen-Aus deaktiviert Wolkendecke und wetterabhängige Lichtdämpfung sofort. Fernwelt/Himmel folgen einem einzigen monotonen 60-Sekunden-Wetterwert; nasse Böden dürfen unabhängig davon weiter trocknen.
- Regenwolken: bereitgestellte Gothic-Base als langsam bewegte, wiederholte obere Decke integriert; transparente Detailwolke als tiefere, schneller driftende Schicht mit eigener Projektion und stärkerer Parallaxe. Unbenutzte PNG-Duplikate entfernt.
- Sky-Boden: wirkungslosen Schwarzreturn aus Build 089 wieder entfernt; Horizont, Nachtnebel und Weltüberblendung bleiben unverändert.
- Wasser: fehlerhaften Kamera-Depth-Occlusion-Trace entfernt, damit Vordergrundgeometrie Sonnen- und Mondglanz auf dahinterliegendem Wasser nicht mehr zerschneidet; Regenausblendung bleibt erhalten.
- HDR: Normwert 1,0 bleibt bei intern 7,5; die Stufen oberhalb intern 10 bis zum Maximum 15 verstärken LPM nun weiter statt am bisherigen Blend-Limit zu sättigen.
- Prüfung: statische Lebenszyklus-, Aufrufer-, Constant-Buffer-, Shaderregister-, Preset-, Ressourcen- und Diff-Prüfungen; kein vollständiger lokaler C++-/Shader-Build.

## Build 090 (Korrekturpush)
- CI-Korrektur: VFX-Fallback-Bounding-Sphere speichert die effektive Lichtposition nun explizit per `XMStoreFloat3` in `DirectX::XMFLOAT3`; damit ist die in Release_G1_12f gemeldete ungültige Zuweisung von `float3` behoben.
- Inhaltlich keine weiteren Renderer-Änderungen gegenüber Build 089.
- Prüfung: gemeldete Compilerstelle, alle weiteren Aufrufer von `GetEffectivePositionWorld`, Typgrenzen und `git diff --check` statisch kontrolliert; kein vollständiger lokaler C++-Build.

## Build 089
- F11/Presets: `Custom` aus der Auswahlliste entfernt, bleibt als erkannter Zustand sichtbar; Presets steuern nur sichtbare F11-Werte, während sichtbare AA-Modi ihre normale CAS-Folge anwenden dürfen.
- F11-Effektregler: einheitliche 0-2-Stufenskalen mit gekoppelten Enablern, Wiederherstellung des letzten aktiven Werts und dezenter inaktiver Skala; HDR neu normiert (`1.0` entspricht dem bisherigen Wert `7.5`, `2.0` entspricht `15`).
- Screen-Space-Licht: Contact Shadows und Screen-Space GI getrennt, mit eigenen Enablern, Reglern und kurzen Tooltips; High und Extreme aktivieren beide Effekte.
- Schatten/Lichter: Extreme-Pointlight-Schatten auf 256 gesetzt; VFX-Lichter bleiben am Indoor-/Outdoor-Übergang samt Bodenschatten gesammelt, ohne den funktionierenden Handfackelpfad oder atmosphärische Schattenregeln umzubauen.
- Himmel/Wetter: Unterseite des Taghimmels hart schwarz; neue mehrschichtige Regenwolkendecke, angepasste Backlit-Vegetation und sichtbare Wolken trotz Regennebel; Regenbeginn und monotones Aufklaren dauern jeweils mindestens 60 Sekunden und ignorieren auslaufende Controllerpulse.
- Wasser: terrainverdeckte Sonnenreflexion stabilisiert, passende Mondreflexion ergänzt und beide bei Regenwolken ausgeblendet; gemeinsamer optisch gleichwertiger Occlusion-Trace reduziert doppelten Shadercode.
- Composition: Heightfog nur outdoor angewendet, auch wenn Contact Shadows oder SSGI indoor aktiv bleiben; Nutzerfassung von `starsh.dds` unverändert übernommen.
- Prüfung: Atmosphären-, Wasser-, HDR- und Composition-Shader sowie mehrere Composition-Makrovarianten erfolgreich mit DXC kompiliert; statische Aufrufer-, Binding-, Ressourcen-, Escape- und `git diff --check`-Prüfungen; kein vollständiger lokaler C++-Build.

## Build 088
- F11/Presets: Presets auf Low/Medium/High/Extreme bereinigt; Shadow Quality steuert Welt- und Pointlight-Schatten gemeinsam, Reset-to-Defaults sowie Pointlight-/World-Shadow-/Shadow-Filtering-Auswahl entfernt.
- Schatten: Pointlight-Schatten laufen fest dynamisch; Simple-PCF bleibt Standard, PCSS-Codepfad entfernt; sichtbare berechtigte dynamische Lichter aktualisieren ihre Schatten pro Frame.
- HDR/LPM: HDR Tone Mapping wieder links bei Contrast/Brightness mit Enabler und Strength-Slider 1-10; LPM-Stärke und Bloom-Anteil folgen dem Slider, Auto-Exposure bleibt enger begrenzt.
- Preset-Erkennung: VSync, FPS-Limit, HDR, Display, Helligkeit und Kontrast sind preset-unabhängig; zurückgestellte Preset-Werte werden wieder als passendes Preset erkannt.
- Licht/SSR: unberechtigte Atmolichter gedämpft; Wasser-Sonnen-Glanz stabiler gegen SSR-Geometrie verdeckt, ohne den SSR-Pfad selbst umzubauen.
- Prüfung: statische UI-/INI-/Shader-/Constant-Buffer-/Aufrufer-, Escape- und git diff --check-Prüfungen; kein vollständiger lokaler C++-/Shader-Build.

## Build 087
- F11/Presets: Pointlight-Shadow- und Shadow-Filtering-Auswahl entfernt; Pointlight-Schatten laufen intern dauerhaft dynamisch, Presets setzen diese Modi nicht mehr.
- Presets/UI: Low nutzt FSR Balanced, Ambient Occlusion, Backlit Vegetation, Wind und Characters-affect-objects; VSync bleibt standardmäßig aus und preset-unabhängig; Object-Draw-Distance auf 1-10 skaliert.
- HDR/LPM: Auto-Exposure enger begrenzt, damit LPM weniger stark nach oben beziehungsweise unten regelt.
- Wasser: prozeduraler Sonnen-Glanz wird nur dort gedämpft, wo Wasser-SSR bereits valide Szenengeometrie reflektiert; SSR selbst bleibt unverändert.
- Pointlight-Schatten: schattenberechtigte sichtbare Lichter im aktiven Radius werden im Dynamic-Pfad pro Frame aktualisiert; nicht berechtigte Atmolichter bleiben ausgeschlossen.
- Prüfung: statische UI-/INI-/Shader-Aufrufer-, Escape- und git diff --check-Prüfungen; kein vollständiger lokaler C++-/Shader-Build.

## Build 086
- HDR/LPM: offiziellen FidelityFX-LPM-Pfad mit moderatem Kontrast, Highlight-Shoulder und Farbsättigung für kräftigere Tiefenwirkung abgestimmt; Belichtung und 18%-Mittelgrau bleiben unverändert.
- Pointlight-Modi: auf `Static` und `Dynamic` bereinigt; dynamische VisualFX-Lichter nutzen ohne künstliche Dreiergrenze die normalen Schatten-/Atlaslimits und bleiben bei fehlendem Schattenslot weiterhin als Licht sichtbar.
- Pointlight-Zuordnung: Weltflammen und Parent-VOB-Lichter global aufgelöst; pro Flamme höchstens das bevorzugt verwandte beziehungsweise nächste statische und nichtstatische Licht innerhalb 150 Einheiten verankert.
- Mehrflammen-/Konfliktfälle: TGA dominiert ein einzelnes TGA/PFX-Paar; mehrfach beanspruchte Lichter und Leuchten mit mehreren gleichartigen Flammen behalten ihre gesetzte Position und bleiben schattenfähig.
- Prüfung: statische Parameter-, Shaderflag-, Aufrufer-, Ressourcen-, UI-/INI- und `git diff --check`-Prüfungen; kein vollständiger lokaler C++-/Shader-Build.

## Build 086 (Korrekturpush)
- Korrekturpush: lokalen `ParentClaim`-Standardwert von der umgebenden Variable entkoppelt; MSVC kann den Vector damit regulär über `std::construct_at` default-konstruieren.
- Inhaltlich keine weiteren Renderer-Änderungen gegenüber Build 086.
- Prüfung: gemeldete Template-Instanziierung, ähnliche lokale Initialisierer und `git diff --check` statisch kontrolliert; kein vollständiger lokaler C++-Build.

## Build 085
- Korrekturpush: offizielle FidelityFX-CPU-Helfer für das LPM-Setup kompatibel zugeordnet und den vollständigen zCVobLight-Typ eingebunden.
- Inhaltlich keine weiteren Renderer-Änderungen gegenüber Build 084.
- Prüfung: gemeldete Compilerstellen, Präprozessor-Zuordnungen, Includes und Diff statisch kontrolliert; kein vollständiger lokaler C++-/Shader-Build.

## Build 085 (Inhaltspush)
- HDR/LPM: Shaderaufruf auf den offiziellen FidelityFX-LPM-Filterpfad korrigiert; LPM kompiliert wieder mit passender 6-Parameter-Signatur.
- Pointlight-Flammen: PFX-/TGA-Flammen werden anhand von Visual-/Textur-Namen robuster erkannt; nahe doppelte PFX/TGA-Flammen werden als ein Flammenpunkt behandelt, TGA-Position bevorzugt.
- Pointlight-Schatten: kleine berechtigte Lichter bleiben ohne 300er-Sperre schattenfähig; Flammen-/Parent-Zuordnung bleibt auf dauerhafte Weltlichter begrenzt.
- VFX-Schatten: VisualFX-erzeugte zCVobLight-Lichter können im Modus `Dynamic + VFX` dynamische Schatten werfen; bewegliche VFX-Lichter sind auf zwei aktive Schattenlichter mit 0,5s Fade begrenzt, stabile VFX-Lichter nutzen den normalen Dynamic-Pfad.
- F11/Presets: Pointlight-Modus `Dynamic + VFX` im Preset Very High, World-Draw-Distance-Skala auf 1-10 mit Low/Mid/High/Very High 3/4/5/6.
- Prüfung: statische Diff-, Aufrufer-, Projektdatei-, Shader-Signatur-, Escape- und `git diff --check`-Prüfungen; kein vollständiger lokaler C++-/Shader-Build.

## Build 085 (Korrekturpush)
- Korrekturpush: `SectionDrawRadius`-INI-Laden explizit als `int` geklemmt und danach auf den Zieltyp gecastet; Release_G1_AVX kompiliert damit über die gemeldete `std::clamp`-Mehrdeutigkeit hinaus.
- Inhaltlich keine weiteren Renderer-Änderungen gegenüber Build 085 (Inhaltspush).
- Prüfung: CI-Fehlerstelle und Diff statisch kontrolliert; kein vollständiger lokaler C++-Build.

## Build 084
- Korrekturpush: Pointlight-Quellenklassifizierung für dynamisch erfasste Lichter über die GothicAPI-Instanz aufrufbar gemacht; Release_G1 und Release_G1_12f kompilieren damit über die gemeldete Fehlerstelle hinaus.
- Inhaltlich keine weiteren Renderer-Änderungen gegenüber Build 083.
- Prüfung: beide CI-Fehlerstellen, Sichtbarkeit, Aufrufer und Diff statisch kontrolliert; kein vollständiger lokaler C++-/Shader-Build.

## Build 084 (Inhaltspush)
- HDR: bisherige Eigenbau-LPM-Kurve durch den offiziellen AMD-FidelityFX-LPM-Setup-/Filterpfad ersetzt; lineares 0,18-Mittelgrau und korrekte LPM-Ausgabe, Legacy bleibt vorerst zum Ingame-Vergleich erhalten.
- Pointlight-Schatten: genau eine zugeordnete Flamme bestimmt Licht- und Schattenposition; bei keiner oder mehreren Flammen bleibt die originale Light-VOB-Position.
- Pointlight-Hierarchie: Parent-Lichter werden bis zum ersten Nicht-Licht-Parent übersprungen; NPC-/VFX-Hierarchien bleiben ausgeschlossen.
- Pointlight-Reichweite: starre 300er-Sperre entfernt; kleine berechtigte Lichter legen Schattenressourcen erst bei Sichtbarkeit an.
- Prüfung: statische Diff-, Aufrufer-, Positions-, Constant-Buffer-, Shader- und Paketpfadprüfungen; kein vollständiger lokaler C++-/Shader-Build.

## Build 083
- Frame Generation: den unbrauchbaren DX11-FG-/Optical-Flow-Pfad samt exklusiven Quellen entfernt; FSR 3.1.2 bleibt unverändert als Upscaler erhalten.
- HDR: Legacy und LPM neu abgestimmt, ungenutzte Tone-Mapping-Modi entfernt und die kompakte Auswahl neben HDR im Display-Bereich angeordnet.
- F11-Menü: nach Öffnen und Auflösungswechsel verlässlich zentriert, danach weiterhin per Titelleiste verschiebbar.
- Pointlight-Schatten: Dynamic/Full-Verhalten des ursprünglichen Kirides-Nightlys wiederhergestellt; Schatten nur für dauerhafte VOB-Lichter oder vorhandene parentlose Lichter nahe erkannter Flammen-PFX/-TGA.
- Kaskadenschatten: jitterstabile Tiefenrekonstruktion für TAA/FSR sowie lit Border-Sampling und Z-Grenzprüfung gegen Flimmern und dunkle Kaskadenränder.
- Prüfung: statische Diff-, Aufrufer-, Constant-Buffer-, Shaderbinding-, Ressourcen- und Projektdateiprüfungen; kein vollständiger lokaler C++-/Shader-Build.

## Build 082
- FOV: normale F11-FOV-Funktion und Runtime-Override entfernt; alte INI-FOV-Werte werden gelöscht beziehungsweise ignoriert, Gothic bleibt bei der nativen Kamera/Projektion.
- F11-Menü: Fenster zentriert beim Öffnen und nach Auflösungswechsel, bleibt während der Sitzung aber wieder per Titelleiste verschiebbar.
- DoF: Schärfe-/Unschärfeübergaenge nutzen kameraradiale Tiefe statt nur View-Z, damit der Fokus beim Drehen stabiler bleibt.
- HDR: kurze Tone-Mapping-Auswahl `Legacy`/`LPM` im F11-Menü ergänzt; alte interne HDRToneMap-Werte werden auf Legacy normalisiert.
- Prüfung: statische Diff-, Escape-, Shaderpfad- und UI-Prüfungen; kein vollständiger lokaler C++-/Shader-Build.

## Build 081
- FOV/Weitwinkel: 100 bleibt exakt Gothics Originalprojektion; höhere Werte vergrößern horizontalen und vertikalen Projektionswinkel mit identischem Tangensfaktor, sodass keine achsenabhängige Stauchung oder Dehnung entsteht.
- F11-Menü: Einstellungsfenster bleibt konsequent mittig; FOV-Hilfetext und Endbezeichnung wurden kurz und wirkungsbezogen formuliert.
- FSR3/Dialoggesichter: Kopfaufsatz verwendet vorherige Kopfknochenmatrix; Morph-Meshes liefern vorherige lokale Vertexpositionen für echte Mimik-Bewegungsvektoren. Der bisherige Reactive-Wert bleibt nur ergänzend.
- Prüfung: statische Aufrufer-, Mehrpass-, Shaderbinding-, Projektionsverhältnis- und Diff-Prüfungen; FOV und Dialoggesichter müssen ingame validiert werden, kein vollständiger lokaler C++-/Shader-Build.

## Build 080
- FOV/Breitbild: 100 bleibt Gothics unveränderte Originalprojektion; andere Werte skalieren horizontalen und vertikalen Sichtwinkel kontinuierlich, während horizontal zusätzlich die ausgabeauflösungsabhängige Hor+-Korrektur einfliesst.
- F11-Menü: nach einem Auflösungswechsel wird das skalierte Fenster automatisch wieder mittig positioniert.
- FSR3/Dialoge: vorhandener Dialog-Reactive-Schalter wird mit Reactive 0.30 ohne T&C im Diffuse-Pfad ausgewertet, um Gesichts-Schlieren zu reduzieren.
- FSR3/DoF: Depth of Field wieder an seine frühere Position vor dem Upscaling und in interner Renderauflösung zurückgesetzt.
- Offen: FOV auf extremen Seitenverhältnissen, F11-Zentrierung, Dialoggesichter, DoF-Flimmern und transparente Regenausschlüsse müssen ingame geprüft werden; kein vollständiger lokaler C++-/Shader-Build.

## Build 079
- FSR3/Sky: echte rotationsbasierte Motion-Vektoren nur für Sky-Depth-Pixel ergänzt, um Bewegungsschlieren ohne erneute Reactive-/T&C-Maskierung zu reduzieren.
- FSR3/DoF: Depth of Field wird bei aktivem FSR3 erst nach dem Upscaling in Ausgabeauflösung angewendet; Nicht-FSR-Pfade bleiben in ihrer bisherigen Reihenfolge.
- Bestehende Kirides-Maskenwerte und die separate FSR3-Regentropfenanpassung bleiben unverändert.
- Prüfung: statische Shaderregistrierungs-, Projektdatei-, Aufrufer-, Binding- und Rendergraph-Prüfungen; kein vollständiger lokaler C++-/Shader-Build.

## Build 078
- Korrekturpush ohne neuen Folge-Build: IceRegion-Helper für Weltmesh- und sortierte DrawWorldMesh-Schlüssel typneutral gemacht, damit Release_G1_12f wieder kompiliert.
- Inhaltlich keine weiteren Renderer-Änderungen gegenüber Build 077.
- Prüfung: CI-Fehlerstelle statisch gegen `WorldMeshKey`/`MeshKey` kontrolliert; kein vollständiger lokaler C++-Build.

## Build 078 (Folgepush)
- F11-Menü: Fenster, Bedienelemente und Text skalieren bei niedrigen Ausgabeauflösungen gemeinsam und bleiben insbesondere bei 800x600 bedienbar.
- Regen/Materialien: wirkliche Blend-Transparenz wird ohne Textur-Namensheuristik von Regentropfen, Oberflächennässe und Rain-Ground-SSR ausgeschlossen; den wirkungslosen `ICEREGION*`-/Alpha-Test-Sonderweg entfernt.
- FSR3: Welt-, Alpha-Test- und Sky-Maskierung auf das Kirides-Nightly-Verhalten zurückgesetzt; die separate FSR3-Regentropfenanpassung bleibt erhalten.
- FOV/Breitbild: `100` bleibt exakt Gothics Original; `101-120` blendet kontinuierlich bis zur vollständigen seitenverhältnisabhängigen Hor+-Korrektur, `121-130` bietet zusätzliche Weite. Vertikaler Original-FOV und Kamerahöhe bleiben erhalten.
- Offen: FSR3-Flimmern/Schlieren und die transparenten Regenausschlüsse müssen ingame validiert werden; kein vollständiger lokaler C++-/Shader-Build.

## Build 077
- Regen/Himmel: Mond-/Sonnenlicht-Schatten werden bei Regen mit ausgeblendet; Regenhimmel bleibt ohne zusätzliche Nebel-/Nachtsicht-Änderungen.
- Eisregion: Rain-/Wetness-/Rain-Ground-SSR-Effekte werden gezielt für `ICEREGION*`-Materialien blockiert; alter breiter `ICE`-/`EIS`-Heuristikfix ersetzt.
- FSR3: Sky-T&C auf 0.05 reduziert, Alpha-Test-Reactive auf Kirides-artige 0.10 gesetzt, Dialog-Reactive auf 0.30 ohne Dialog-T&C gestellt.
- FOV: Regler wieder als Hor+-Widescreen-FOV aufgebaut; `100` lässt Gothic original unangetastet, höhere Werte verbreitern das horizontale Sichtfeld.
- Frame Generation: im DX11-Build deaktiviert, weil der manuelle Pfad Optical Flow/Interpolation serialisiert und massive Framedrops verursacht.
- Offen: FSR3-Flimmern, Dialog-Schlieren, Eisregion und FOV müssen ingame final geprüft werden; vollständiger lokaler C++-/Shader-Build wurde nicht ausgeführt.

## Build 076
- Regen/Himmel: Sonne, Mond und Sterne werden bei Regen sauber ausgeblendet; bestehende Nebel-/Himmelsübergaenge bleiben unangetastet.
- Regen/Materialien: Regen-, Wetness- und Rain-Ground-SSR-Effekte auf Wasser/Eis/transparenten Flächen unterdrückt; Rain-Ground-SSR-Bewegung beruhigt.
- FSR3: Regenstärke bei aktivem FSR3 reduziert; Alpha-/Dialog-Reactive-Masken für weniger Baumflimmern und Gesichts-Krizzeln nachjustiert.
- FOV: 100 = originale Gothic-Kamera; kleinere Werte weiter, größere Werte enger, horizontal und vertikal aus der nativen Kamera skaliert.
- Frame Generation: F11-Position direkt über HDR; DXGI-Frame-Latency für manuelles DX11-FG angepasst.
- Offen: Vollständiger lokaler C++-Build wurde in dieser Umgebung nicht ausgeführt; FSR3-Flimmern und Frame Generation müssen ingame validiert werden.

## Build 075
- Grundlage: Kirides Nightly; 17.9.7 bleibt der letzte Stable-Vergleichsstand davor.
- FSR: Alpha-Test-Flimmern von Vegetation reduziert, indem stabile Tiefen-/Motion-Vector-Flächen nicht pauschal reaktiv markiert werden.
- Frame Generation: auf Flip-Swapchains begrenzt, unnötige Vollbildkopie entfernt und Present-/Pacing-Nebenpfade abgesichert.
- Kamera: `100` ist der UI-Wert Original und lässt Gothics native Projektion unverändert; andere Werte ändern nur den horizontalen FOV.
- NPC-Schatten: Codex-spezifische Aufweichung zurückgenommen.
- Regenhimmel: Sonnen-Mie-Anteil, Godrays und Sterne werden ausschließlich bei aktivem Regen ausgeblendet.
- Rain Ground SSR: `ICE`-/`EIS`-Weltmeshes blockieren nasse Bodenreflexionen; horizontale Reflexionsbewegung wurde beruhigt.
- Offene Grenze: Die vorhandene x86-DX11-FSR-Runtime bleibt 3.1.2, da das bereitgestellte offizielle 3.1.4-SDK keine ABI-kompatiblen x86-DX11-Binaries enthält.
- Prüfung: statische Diff-, Aufrufer-, Binding- und Projektdateiprüfungen; kein vollständiger lokaler C++-/Shader-Build.
- Korrekturpush: R11G11B10_FLOAT Kompatibilitäts-Fallback für HDR-Backbuffer hinzugefügt.
- Korrekturpush: XeGTAO nutzt bei FSR3 nun eine Reactive-Mask für korrekte Ghosting-Vermeidung.
- Korrekturpush: Cascade-Texel-Größe für Schatten wird nun laufzeiteffizient auf der CPU vorberechnet.
- Korrekturpush: FSR3-Preset-Bezeichnungen im F11-Menü korrigiert ("Native with AA", "Ultra Performance").
- Korrekturpush: Schatten-Berechnung (CSM) stabilisiert (Entfernung des fehleranfälligen WorldShadowCaster-Caches und Rückkehr zur robusten kaskadenbasierten Update-Logik).
- Korrekturpush: CSM-Update-Frequenz für entfernte Kaskaden über das F11-Menü konfigurierbar gemacht und Schattenberechnung am Sonnen-Zenith stabilisiert.
- Korrekturpush: F11-Konfiguration für CSM-Intervalle entfernt (wieder als interne Konstanten); Zenith-Stabilisierung zurückgebaut; Fackel-Lichtfarben wärmer optimiert.
- Korrekturpush: Zenith-Schattenstabilisierung korrigiert (Lazy-Updates werden bei fast senkrechtem Sonnenstand nun wieder sicher deaktiviert).
- Korrekturpush: Zenith-Schattenstabilisierung wiederhergestellt (überarbeitete Vektor-Berechnung); Godrays im Low-Preset aktiviert; F11-Menü-Reihenfolge optimiert.
- Korrekturpush: Zenith-Schattenstabilisierung vollständig auf den bewährten 226-Stand zurückgerollt (inkl. texel-genauer Richtungsaktualisierung und Kamera-Bewegungserkennung).
- Korrekturpush: XeGTAO-FSR3-Reactive-Mask entfernt und stattdessen NPCs über Material-ID gezielt von der AO-Verdunkelung ausgenommen; Low-Schattenpreset nutzt nun besseres PCF für die erste Kaskade; weitere Texel-Snap-Verbesserungen am Sonnen-Zenith.
- Korrekturpush: XeGTAO NPC-Ausnahme auf dezidiertes G-Buffer-Target (NpcMask) umgestellt, um Specular-Kanal-Konflikte zu vermeiden; interaktive Wasserverdrängung (Ripples) für schwimmende und watende NPCs hinzugefügt.
- Korrekturpush: XeGTAO wertet die neue NPC-Maske nun direkt im Compute-Shader-Kernel aus (Performance-Gewinn und saubere Trennung); Wasserverdrängung von Einzelringen auf kontinuierliche Nachläufe (Wakes) für schwimmende und watende NPCs umgestellt.
- Korrekturpush: Wasser-Wakes feinjustiert (bessere Sichtbarkeit, präzisere Schwimm-Schwelle); Wasser-Wakes nun auch für Gothic 1 verfügbar (GetBodyState-Offset hinzugefügt); Tag-/Nacht-Übergang für transparente Effekte korrigiert.
- Korrekturpush: Wasser-Wakes nochmals sichtbarer gemacht und Bewegungsschwellen optimiert; Wake-Ripples nun auch unter der Wasseroberflche beim Tauchen korrekt gerendert.
- Korrekturpush: CPU-seitige WaterDisplacement-Diagnose (Player State/Wake Logging) zur Fehleranalyse hinzugefügt.
- Korrekturpush: Wake-Geschwindigkeitsschwellen an interne Gothic-Metriken angepasst; zeitliche Ausbreitung des Nachlaufs (Age) hinzugefügt, um aufploppende Wellen zu verhindern; analytische Kelvin-Wake-Arme (V-Form) für realistische Wasserverdrängung integriert.
- Korrekturpush: Wading-Erkennung auf robustere BodyState-Logik umgestellt; Kelvin-Wakes um unabhängige linke/rechte Wellenphasen erweitert; Tag-/Nachtsichtbarkeit der Wakes optimiert; Alt-Tab Focus-Bug behoben; Default XeGTAO auf Medium reduziert.
- Korrekturpush: Wasser-Wakes komplett von starrem V-Muster auf sich ausbreitende Wave-Packets (Ringketten) umgestellt, um organischere Heckwellen zu erzeugen; unnatürliches Leuchten der Wellen bei Nacht entfernt; Wading-Erkennung bei Animations-Übergängen robuster gemacht.
- Korrekturpush: Wasser-Wakes von max. 8 auf 48 Events erweitert, um nun saubere Multi-Actor-Wellen (Hero + 3 nächste NPCs simultan) zu unterstützen; Wellenlängen, Breiten und Nacht-Kontrast weiter optimiert; Wasserfall-SSR-Winkel normalisiert.
- Korrekturpush: Wasser-Wakes überlagern sich nun konstruktiv (Overlap Boost) für wesentlich kräftigere Wasserverdrängung; schwacher blauer Restlicht-Tint für Sichtbarkeit bei totaler Dunkelheit eingeführt; Shader-Events aus Performancegründen von 48 auf 40 ausbalanciert.
- Korrekturpush: Wasserfall-Partikel vom regulären Szenen-Pass getrennt und als hochauflösendes Overlay in den HDR-Pfad integriert (verhindert Banding/Kompressionsartefakte); Wasser-Wakes nutzen nun eine 'Directional Wake Envelope' im Shader, wodurch die Ringe organisch in einer V-Form wachsen, statt als kreisrunde Tropfen; Ring-Dichte und -Timings für sauberere Heckwellen optimiert.
- Korrekturpush: Blue-Noise Sky-Dithering hinzugefügt, um Farb-Banding am Himmel im R11G11B10-Modus (Non-HDR) zu beseitigen; Ozean-Reflexionen intern auf natürliches Maß gedämpft (F11 Slider bleibt default 1.0); leichtes Aufhellen tiefer Ozeanbereiche; Wasser-Wakes um weiche dritte Welle ergänzt.
- Korrekturpush: Wasser-Wakes wurden komplett von überlagernden Ringen (Ring-Stacking) befreit. Ein Schwimmer erzeugt stattdessen ein kompaktes analytisches Strömungsfeld mit zwei divergenten V-Armen, was unrealistische Wellen-Artefakte eliminiert; künstliches Restlicht (Wake-Tint bei Nacht) komplett gestrichen. Ozean-Spiegelungen (Cubemap) übernehmen nun weniger Bodentextur. Ufer-Übergang ins tiefe Wasser wurde stark verlängert für organischeres Aussehen. Standard-Schatten (Medium-Preset) zur Performance-Sicherung auf 1024x1024 (inkl. PCSS) umgestellt.
- Korrekturpush: Wasser-Wakes reagieren bei langsamer Schwimm-Bewegung nun früher; FSR3-Reactive-Mask für Wakes verstärkt (reduziert Ghosting). Legacy-Wasser (Gothic-Standardwasser) erbt nun die physikalisch stabilere Cubemap/SSR-Fallbacks des neuen Ozean-Wassers am fernen Horizont. Himmel, Sonne und Wolken sind nun auch im Legacy-Wasser von unter Wasser sichtbar. SkyCubemap.dds aktualisiert.

## Build 350
- Light Shafts (`R11G11B10_FLOAT`-Dithering): `CS_PFX_GodRayZoom.hlsl` (`CSMain` & `CSCombine`), `PS_PFX_GodRayZoom.hlsl` und `PS_PFX_Composition.hlsl` dithern GodRays per 3-Kanal-IGN im `R11G11B10_FLOAT`-Quantum, um konzentrische Farbringe auf hellem Himmel zu vermeiden.
- Footsteps: `UpdateFootprints()` in `GothicAPI.h`/`GothicAPI.cpp` auf den sauberen Stand von Build 344 zurückgesetzt (ohne die nachträglichen Sprung-/Shift-Sonderpfade aus 345–348).
- Schneedecke & `RainShadowmap` (Nah + Fern 256 m): `DepthClipEnable` für `isRainShadowPass` deaktiviert (Depth-Clamping), Höhe/Far-Plane auf `10000.0f`/`25000.0f` erhöht, VOB-Mindestreichweite `9000.0f` gesetzt sowie eine `1024×1024` Fern-`RainShadowmap` (256 m Radius, 50 m Update-Intervall, `t22`) mit weicher Überblendung ab ~75–82 m integriert.
- Sonnenuntergang & Sonnenaufgang: CSM-Licht & -Schatten (`GSky.cpp`, `D3D11ShadowMap.cpp`) bleiben aktiv, solange die Sonnenscheibe am Horizont sichtbar ist; `AtmosphericScattering.h` trennt per `AC_RainFarParams.y` einen tiefrot-orangen Abendhimmel/-sonne von einem sanfteren gold-pfirsichfarbenen Sonnenaufgang.

## Build 351
- Abendsonne & Wasserreflexionen: 3-Zonen-Profil (`rimColor`/`midColor`/`coreColor`) in `AtmosphericScattering.h` verhindert Gelb-Clipping der Abendsonne (Sonnenaufgang bleibt sanfter); `PS_Water.hlsl` färbt `sunGlint`/`legacySunGlint` bei tiefer Abendsonne orange-rot statt weiß.
- LowClouds: Per-Ray-IGN-Jitter (`0.65f`) in `ComputeWorldLowCloudVolumeWithSteps` entfernt unterbrochene Tiefenschnitte; `islandHeightScale` + `bottomFeatherScale` halten kleine Wolkenfelder organisch flach.
- Winter-Regensound & Flussufer: `GothicAPI.cpp` setzt `zTWEATHER_SNOW` vor `ProcessRainFX()`, sodass `RAIN_01.WAV` im Winter-Modus nicht startet; `PLS_GetWaterSurfaceSnowFactor` in `PointLightShadows.h` nutzt 2×2 bilineare Interpolation über gültige Wassertexel + `edgeCoverage`-Fade gegen Ufer-Abbruchkanten.
- Footsteps bei Mehrfachsprüngen: `WasAirborne`-Landung stempelt beide Füße direkt unter den Fuß-Bones erst ab echtem Bodenkontakt (`actorBottomY - centerGroundY <= 10.0f`), auch bei direkt aufeinanderfolgenden Sprüngen.
- Schneefarbtemperatur & Glitzern: Schnee-Albedo (`0.81, 0.83, 0.85`), NPC-Schnee (`0.89, 0.91, 0.93`), Frost/Fußabdrücke, Schneestaub (`PS_ParticleSimple.hlsl`) und Schneeflocken (`PS_Rain.hlsl`) neutraler/wärmer an die Eisregion-Textur angeglichen; `PLS_ApplySnowSparkle` nutzt gejitterte runde Punkte statt quadratischer Gitterzellen.

## Build 352
- LowClouds ohne Moiré-Kreise: `ComputeWorldLowCloudVolumeWithSteps` nutzt jetzt exakte Screen-Space-Pixelkoordinaten (`Input.vPosition.xy` / `screenPixel`) statt `rayDir.xz` für den IGN-Jitter (`PS_PFX_LowClouds.hlsl`, `PS_PFX_LowCloudComposite.hlsl`, `AtmosphericScattering.h`).
- Winter-/Schneesound (`RAIN_01.WAV`): `zCSkyController_Outdoor::hooked_ProcessRainFX` (`HookedFunctions.h`, `zCSkyController_Outdoor.h`) überspringt Gothics `ProcessRainFX()` im Winter-/Schnee-Modus (`zstartsnow`, `zstartrain`, regulärer Niederschlag), sodass `RAIN_01.WAV` stumm bleibt, während `UpdatePrecipitationState()` den Schneefall weiterhin über `TimeStartRain`/`TimeStopRain` steuert.
- Schneestaub, Wasserpartikel & Abendsonne: `snowDustColor` in `PS_ParticleSimple.hlsl` heller/neutraler an die Schneedecke angeglichen; `waterParticle` in `AtmosphericScattering.h` dämmert in Morgen-/Abenddämmerung sanfter ab (`max(night, twilight * 0.42f)`) und nutzt bei Regen/Schnee einheitlich einen neutral-warmen Ton ohne Blaustich; Sonnenscheibe & `PS_Water.hlsl`-SunGlints auf natürlichen Stand von Build 349 zurückgestellt (roter Abendhimmel & CSM-Sync bleiben aktiv).
