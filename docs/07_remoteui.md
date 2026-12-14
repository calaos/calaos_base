# RemoteUI — Appareils embarqués connectés

## Vue d'ensemble

Le sous-système RemoteUI permet à des appareils embarqués (tableaux de bord, panneaux muraux,
ESP32-S3, Waveshare/Luckfox 86-panel, etc.) de se connecter au serveur Calaos via WebSocket avec
authentification **HMAC-SHA256**.

L'appareil peut :
- recevoir l'état des IOs référencés par ses pages ;
- écrire les IOs que ses widgets nomment, et eux seuls ;
- remonter l'état de ses relais physiques ;
- recevoir des mises à jour firmware OTA.

> **Provenance.** Aucun des 145 fichiers de référence de `tests/core/golden/` ne couvre RemoteUI
> (vérifié : `grep -rl remote_ui tests/core/golden/` ne renvoie rien). Toutes les affirmations
> ci-dessous sont adossées au **code** (`Fichier.cpp:ligne` vérifié) ou aux trois suites de test
> RemoteUI listées en fin de document. Le fichier
> [src/bin/calaos_server/RemoteUI/remote-ui.md](../src/bin/calaos_server/RemoteUI/remote-ui.md)
> est une **spécification**, pas une description du code : sur plusieurs points elle diverge de ce
> qui est implémenté (voir « Écarts spec / code » plus bas).

---

## Architecture

```
[Appareil embarqué]
       ↕ WebSocket sur /api/v3/remote_ui/ws
[RemoteUIWebSocketHandler]  (par connexion, dérive de JsonApiHandlerWS)
       ↕
[RemoteUIManager]           (singleton, registre global)
       ↕
[RemoteUI IO]               (dans ListeRoom, + RemoteUIOutputRelay pour les relais)
```

⚠️ Rien dans le chemin RemoteUI n'impose TLS : la réponse de provisioning distribue une URL
**`ws://`** en clair (dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:613`).

---

## RemoteUI (IO)

**Dossier :** [src/bin/calaos_server/IO/RemoteUI/](../src/bin/calaos_server/IO/RemoteUI/)

Un IO de type `RemoteUI` représente un appareil embarqué dans le modèle de données. Il vit dans
**`io.xml`**, sous un nœud de pièce, comme les autres IOs (dérivé,
`src/bin/calaos_server/Room.cpp:175` ; le provisioning persiste via
`Config::Instance().SaveConfigIO()`, `src/bin/calaos_server/RemoteUI/RemoteUIProvisioningHandler.cpp:208`).

### Paramètres déclarés

(dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:136-145`)

| Paramètre | Type | Obligatoire | Défaut | Description |
|---|---|---|---|---|
| `device_type` | liste | oui | `waveshare-86-panel` | Modèle : `waveshare-86-panel`, `luckfox-86-panel`, `custom` |
| `provisioning_code` | string | oui | — | Code de provisioning pour la mise en service initiale |
| `auth_token` | string | non | — | Token d'authentification (généré au provisioning) |
| `device_manufacturer` | string | non | — | Fabricant remonté par l'appareil |
| `device_platform` | string | non | — | Plateforme remontée par l'appareil |
| `device_secret` | string | non | — | Secret partagé servant de **clé HMAC** |
| `device_version` | string | non | — | Version remontée par l'appareil |
| `grid_h` | int | oui | `3` | Taille horizontale de la grille |
| `grid_w` | int | oui | `3` | Taille verticale de la grille |
| `mac_address` | string | non | — | Adresse MAC de l'appareil |

⚠️ **Le paramètre de token s'appelle `auth_token`, pas `token`.** C'est ce nom que
`RemoteUIManager::getRemoteUIByToken()` interroge (dérivé,
`src/bin/calaos_server/RemoteUI/RemoteUIManager.cpp:96`) et que le provisioning écrit
(`RemoteUIProvisioningHandler.cpp:199`).

Le constructeur pose aussi `set_param("gui_type", "remote_ui")` et, quand `visible` est absent,
`set_param("visible", "false")` (dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:153`,
`:167-168`).

⚠️ Plusieurs paramètres sont **lus sans être déclarés dans `ioDoc`** : `name`, `brightness`,
`timeout`, `theme`, `room`, et les huit `screensaver_*`
(dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:651`, `:658-660`, `:755` et
`src/bin/calaos_server/RemoteUI/RemoteUIWebSocketHandler.cpp:461-466`). Ils n'apparaissent donc
pas dans `io_doc.json`.

### Actions

`set_brightness X`, `set_screensaver_timeout N`, `reset_screensaver_timeout`, `set_page page_id`, `show_notif message`
(dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp`).

`set_screensaver_timeout N` : N entier de 0 à 86400 secondes, 0 désactive le screensaver (et
rallume un écran en veille, côté firmware). Toute autre valeur est refusée avec un log, sans rien
envoyer. La valeur est un **override** par IO remote_ui, écrit dans le cache d'état du serveur
(`iostates.cache`, section `ioparams`, clé `<id>_ScreensaverTimeout`, via
`Config::SaveValueParams`). Le param `screensaver_timeout` d'io.xml n'est jamais modifié.
L'override est relu au démarrage, puis envoyé à l'écran dans le `remote_ui_config_update` complet,
à l'exécution de l'action, à la connexion et à chaque reconnexion. **Tant qu'il est actif, il masque
le timeout réglé dans l'installer**, y compris après un envoi de config depuis l'installer.

`reset_screensaver_timeout` : efface l'override (mémoire et cache) et renvoie à l'écran la valeur
d'io.xml, ce qui rend la main à l'installer. Sans override actif, il n'a pas d'effet utile. L'entrée
de cache d'une IO retirée d'io.xml n'est jamais lue : sans effet, sans plantage.

### `device_info` — aller-retour rétabli (T3.15)

Jusqu'à T3.15, `SaveToXml()` attachait `<calaos:device_info>` au nœud qu'il recevait —
c'est-à-dire le nœud **PIÈCE**, puisque `Room::SaveToXml()` remet son propre élément à chacun de
ses IOs — et le faisait **avant** d'ajouter `<calaos:remote_ui>`. L'élément sortait donc comme
**frère précédent immédiat** de l'appareil qu'il décrit, là où `LoadFromXml()` — qui a toujours
regardé **à l'intérieur** de `<calaos:remote_ui>`, comme le format le documente — ne le trouvait
jamais. Les informations étaient **écrites mais jamais relues**.
(dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:43-67`.)

**Écriture, désormais au bon endroit** (dérivé,
`src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:262-271`) :

```cpp
if (!device_info.empty())
{
    pugi::xml_node device_info_elem = cnode.append_child("calaos:device_info");

    for (auto it = device_info.begin(); it != device_info.end(); ++it)
    {
        if (it.value().is_string())
            XmlUtils::setAttribute(device_info_elem, it.key(), it.value().get<string>());
    }
}
```

`cnode` est le `<calaos:remote_ui>` créé juste avant (`:245`).

**Lecture, avec récupération des orphelins** (dérivé,
`src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:174-199`) : si `node.child("calaos:device_info")`
est vide, `legacyRoomDeviceInfo(node)` remonte les frères **précédents** du nœud `remote_ui`,
saute les nœuds non-éléments, et adopte le premier élément rencontré **s'il** s'appelle
`calaos:device_info` — sinon il n'adopte rien (dérivé, `:64-80`). Un log le signale :
`migrating a <calaos:device_info> found under the room node, it will be saved inside
<calaos:remote_ui>` (`:149-150`).

C'est une **migration unique** : la valeur est resauvegardée au bon endroit, donc l'orphelin
disparaît à la sauvegarde suivante — `Room::SaveToXml()` reconstruit l'élément de pièce depuis le
modèle, il ne rapièce pas l'ancien document (dérivé, `:60-62`). **Aucune action utilisateur
nécessaire.**

**Il n'y a pas de liste fixe de champs** : chaque attribut XML devient une clé JSON de type
chaîne (`:157-158`), et seules les valeurs chaînes sont réécrites (`:261`) — l'aller-retour est
donc sans perte par construction.

⚠️ **Rien ne peuple `device_info` à l'exécution aujourd'hui.** La seule affectation du membre est
`device_info = Json::object();` dans `LoadFromXml` (`:155`) ; le provisioning, lui, écrit des
paramètres d'IO ordinaires (`device_type`, `device_manufacturer`, `device_platform`,
`device_version`, `mac_address` — `RemoteUIProvisioningHandler.cpp:173-185`). `device_info` ne
fait donc aujourd'hui que restituer ce qu'un Calaos Installer ou un fichier hérité y a mis.

---

## RemoteUIManager

**Fichier :** [src/bin/calaos_server/RemoteUI/RemoteUIManager.h](../src/bin/calaos_server/RemoteUI/RemoteUIManager.h)

Singleton gérant toutes les connexions RemoteUI actives, instancié depuis `main()`
(dérivé, `src/bin/calaos_server/main.cpp:151`).

### API publique

(dérivé, `src/bin/calaos_server/RemoteUI/RemoteUIManager.h:86-133`)

```cpp
static RemoteUIManager &Instance();

RemoteUI *getRemoteUI(const string &id);
RemoteUI *getRemoteUIByToken(const string &token);
std::vector<RemoteUI*> getAllRemoteUIs();

bool validateAuthentication(const string &token, const string &timestamp,
                            const string &nonce, const string &hmac,
                            const string &ip_address);
AuthFailureReason validateAuthenticationWithReason(const string &token, const string &timestamp,
                                                   const string &nonce, const string &hmac,
                                                   const string &ip_address);

void notifyAllIOStates();
void notifyOtaUpdates();

bool checkRateLimit(const string &ip_address);
void addNonce(const string &nonce, const string &ip_address);
bool isNonceUsed(const string &nonce) const;

void addWebSocketHandler(const string &remote_ui_id, RemoteUIWebSocketHandler *handler);
void removeWebSocketHandler(const string &remote_ui_id, RemoteUIWebSocketHandler *handler);

void sendCommand(const string &remote_ui_id, const string &msg_type, const Json &data);

size_t getOnlineCount() const;
size_t getTotalCount() const;
size_t getConnectedHandlerCount() const;
```

### Authentification

Le message signé est la concaténation `token:timestamp:nonce`
(capturé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:517`, intégral) :

```cpp
string message = token + ":" + timestamp + ":" + nonce;
```

La clé HMAC est le paramètre **`device_secret`** de l'IO (`:513`), et le condensé est calculé par
`HMAC(EVP_sha256(), …)` d'OpenSSL (`:522-525`).

**En-têtes HTTP du handshake** (dérivé,
`src/bin/calaos_server/RemoteUI/HMACAuthenticator.cpp:36-43`) : `Authorization` (forme
`Bearer <token>`), `X-Auth-Timestamp`, `X-Auth-Nonce`, `X-Auth-HMAC`, plus les facultatifs
`User-Agent`, `Origin`, `X-Device-Version`, `X-Device-Hardware-Id`. **Les quatre premiers sont
obligatoires** (`:48-54`).

**Ordre des contrôles**, défini en un seul endroit — `validateAuthentication()` délègue à
`validateAuthenticationWithReason()` pour que les vérifications ne divergent pas
(dérivé, `src/bin/calaos_server/RemoteUI/RemoteUIManager.cpp:134-141`) :

> rate-limit → rejeu de nonce → longueur de nonce → fenêtre temporelle → HMAC

Le nonce doit faire **exactement 64 caractères hexadécimaux** (32 octets)
(dérivé, `src/bin/calaos_server/RemoteUI/RemoteUIManager.cpp:161-167`).

### Comparaisons en temps constant (T1.6, T2.15)

Deux secrets sont comparés sur ce chemin, et **les deux** le sont en temps constant :

- **Le MAC** — `HMACAuthenticator::constantTimeHexEquals(hmac, result, result_len)`
  (dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:532`). L'implémentation garde d'abord
  la longueur, puis compare les octets bruts avec `CRYPTO_memcmp`
  (dérivé, `src/bin/calaos_server/RemoteUI/HMACAuthenticator.h:126-135`). L'ancien
  `std::string operator==` court-circuitait au premier octet différent, ce qui divulguait par le
  temps de réponse combien de caractères de tête du MAC fourni étaient corrects (`RemoteUI.cpp:526-531`).
- **Le token** (T2.15) — la comparaison est faite par `JsonApi::secureCompare()`
  (capturé, `src/bin/calaos_server/RemoteUI/RemoteUIManager.cpp:96`, intégral) :

  ```cpp
  if (JsonApi::secureCompare(io->get_param("auth_token"), token))
  ```

  Plus aucun `==` sur le token dans ce chemin.

### Limites de sécurité

⚠️ **Elles ne sont pas dans `RemoteUISecurityLimits.h`.** Les trois constantes d'authentification
sont publiques dans `RemoteUIManager.h` (extrait — les commentaires intercalaires sont omis,
`src/bin/calaos_server/RemoteUI/RemoteUIManager.h:137`, `:138`, `:144`) :

```cpp
static constexpr int MAX_ATTEMPTS_PER_MINUTE = 20;
static constexpr int NONCE_EXPIRY_SECONDS = 300; // 5 minutes
static constexpr int TIMESTAMP_TOLERANCE_SECONDS = 30;
```

`RemoteUISecurityLimits.h` porte, lui, **quatre** plafonds anti-épuisement mémoire, et rien
d'autre (dérivé, `src/bin/calaos_server/RemoteUI/RemoteUISecurityLimits.h:27-44`) :

| Constante | Valeur |
|---|---|
| `MAX_REQUEST_BODY_SIZE` | `1024 * 1024` (1 Mio) |
| `MAX_PAGES_PER_REMOTEUI` | `50` |
| `MAX_WIDGETS_PER_PAGE` | `100` |
| `MAX_STRING_LENGTH` | `255` |

Deux minuteries de ménage tournent en continu : purge des nonces toutes les 300 s, purge du
rate-limit toutes les 60 s (dérivé, `src/bin/calaos_server/RemoteUI/RemoteUIManager.cpp:61`,
`:69`).

### Envoi de commandes vers un appareil

```cpp
RemoteUIManager::Instance().sendCommand(remote_ui_id, "remote_ui_set_relay",
    { { "relay", relay_num }, { "state", val } });
```

(capturé, `src/bin/calaos_server/IO/RemoteUI/RemoteUIOutputRelay.cpp:49-50`, intégral.)

### Notifications d'état

```cpp
RemoteUIManager::Instance().notifyAllIOStates();  //états IO à tous les appareils connectés
RemoteUIManager::Instance().notifyOtaUpdates();   //firmwares disponibles
```

---

## RemoteUIWebSocketHandler

**Fichier :** [src/bin/calaos_server/RemoteUI/RemoteUIWebSocketHandler.h](../src/bin/calaos_server/RemoteUI/RemoteUIWebSocketHandler.h)

Gestionnaire de connexion WebSocket pour un appareil RemoteUI. Il dérive de
`JsonApiHandlerWS`, mais un panneau **n'est pas une session utilisateur** (SEC-1) : il n'est
servi que des trois messages que son firmware envoie, et ne lit et n'écrit que ce que sa
configuration référence (voir « Périmètre d'un panneau » plus bas). Avant SEC-1, tout message non
reconnu était délégué à l'API JSON standard : un panneau atteignait `login`, `get_home`,
`set_param`… et pouvait écrire n'importe quel IO.

### Routage et authentification du handshake

L'URL est **`/api/v3/remote_ui/ws`** (dérivé, `src/bin/calaos_server/WebSocket.cpp:275-276`).
L'authentification a lieu **pendant le handshake HTTP**, pas dans un message WebSocket : en cas
d'échec, le serveur répond une erreur HTTP avec le statut mappé et un corps JSON, puis ferme
(dérivé, `src/bin/calaos_server/WebSocket.cpp:290-337`) :

```json
{"error": "invalid_hmac", "status": "authentication_failed"}
```

(dérivé, `src/bin/calaos_server/WebSocket.cpp:304-306` — la valeur d'`error` est celle
d'`authFailureToString()`.)

### Enveloppe des messages

Les messages sont typés par une clé **`msg`** au premier niveau, avec la charge utile sous
`data` — c'est l'enveloppe de `JsonApiHandlerWS::sendJson()`
(dérivé, `src/bin/calaos_server/JsonApiHandlerWS.cpp:83-92`) :

```json
{"msg": "<type>", "data": { … }}
```

⚠️ Ce n'est **pas** une clé `type` : le dispatch entrant lit `message["msg"]`
(dérivé, `src/bin/calaos_server/RemoteUI/RemoteUIWebSocketHandler.cpp:133-135`).

### Messages entrants (appareil → serveur) — trois, et trois seulement

Ce sont les trois que le firmware envoie (`calaos_remote_ui`,
`main/calaos_websocket_manager.cpp` : `setIoState()`, `requestConfig()`, `sendRelayState()`).

| `msg` | Charge utile | Effet |
|---|---|---|
| `remote_ui_get_config` | — | Répond `remote_ui_config` |
| `remote_ui_relay_state` | `data.relay` (int), `data.state` (bool) | Met à jour l'IO relais correspondant sans reboucler |
| `set_state` | `data.id` (chaîne), `data.value` | Délégué à `JsonApiHandlerWS` **seulement si `data.id` est l'`io_id` d'un widget** du panneau |

Tout autre message (`login`, `get_home`, `get_state`, `set_param`, `audio`, …) est refusé : réponse
`{"msg": <type>, "msg_id": <s'il est fourni>, "data": {"error": "forbidden"}}`, et un
avertissement qui nomme le type par un `Utils::logTag()`, jamais en clair. Un `set_state` refusé
répond de même avec `"success": "false"` en plus, même sans `msg_id`. Une trame sans `msg` de type
chaîne est ignorée avec un avertissement.

#### Périmètre d'un panneau (SEC-1)

`RemoteUI::extractReferencedIOs()` calcule deux ensembles :

- **lisible** (`getReferencedIOs()`) : les `io_id` des widgets, plus, pour un widget device, le
  device, ses IOs possédés et les `io`/`command_io` de ses liens (RUI-1), sauf les IOs de rôle
  que le device cache à l'écran (`hiddenFromRemoteUi` : le programme d'un climate). Un widget qui
  nomme directement un de ces IOs le garde. Seuls les événements
  d'IO (`io_changed`, `io_added`, `io_deleted`, `io_prop_deleted`, `io_status_changed`) dont l'`id`
  est lisible sont transmis au panneau ; les autres événements (pièces, scénarios, audio, push)
  ne le sont jamais. Le filtre est le crochet `forwardsEvent()` de `JsonApiHandlerWS`, qui laisse
  tout passer pour les autres clients.
- **écrivable** (`getWritableIOs()`) : les `io_id` des widgets seuls. Un device se commande par
  son propre id ; ses relais, ses IOs possédés et les `command_io` de ses liens ne s'écrivent pas
  directement.

Les ensembles sont recalculés au premier usage après la connexion, à chaque
`remote_ui_config_update` et `remote_ui_io_states`, et au premier usage qui suit un `io_added` ou
un `io_deleted` (un device créé ou supprimé change l'expansion). L'ensemble calculé par
`LoadFromXml()` ne voit pas les devices chargés après l'écran ; il n'est jamais consulté avant ce
premier recalcul.

⚠️ Il n'existe **ni `auth`, ni `relay_update`, ni `config_request`, ni `ota_request`** — ces quatre
types figuraient dans ce document avant la revue E4.5e et **aucun n'est dispatché**.
L'authentification se fait au handshake (voir plus haut), et le rescan OTA est un endpoint HTTP.

Les deux champs de `remote_ui_relay_state` sont obligatoires, et une valeur du mauvais type est
attrapée et ignorée avec un avertissement, sans réponse d'erreur
(dérivé, `RemoteUIWebSocketHandler.cpp:321-373`).

### Messages sortants (serveur → appareil)

| `msg` | Contenu | Site |
|---|---|---|
| `remote_ui_config` | Réponse à `remote_ui_get_config` (`getRemoteUIConfigMessage()`) | `RemoteUIWebSocketHandler.cpp:184-185` |
| `remote_ui_io_states` | États initiaux des IOs référencés par les pages | `RemoteUIWebSocketHandler.cpp:258` |
| `remote_ui_io_color_temp` | Juste après `remote_ui_io_states`, seulement si une lumière référencée a une température de couleur : `{ "<id>": { "color_temp", "color_temp_min", "color_temp_max", "color_mode" } }`, entiers en kelvins | `RemoteUIWebSocketHandler.cpp:450` |
| `remote_ui_config_update` | Configuration complète poussée (voir ci-dessous) | `RemoteUIWebSocketHandler.cpp:466` |
| `remote_ui_fw_update_available` | Firmware disponible | `OtaFirmwareManager.cpp:339` |
| `remote_ui_set_relay` | `{ "relay": <int>, "state": <bool> }` | `IO/RemoteUI/RemoteUIOutputRelay.cpp:49-50` |
| `remote_ui_set_brightness` | `{ "brightness": <int> }` | `IO/RemoteUI/RemoteUI.cpp:678-679` |
| `remote_ui_set_page` | `{ "page_id": … }` | `IO/RemoteUI/RemoteUI.cpp:761-762` |
| `remote_ui_notification` | `{ "message": … }` | `IO/RemoteUI/RemoteUI.cpp:772-773` |
| `event` | Événements d'IO de l'ensemble lisible, hérités de `JsonApiHandlerWS` (le firmware ne lit que `io_changed`) | `JsonApiHandlerWS.cpp:68` |

⚠️ Il n'existe **ni `auth_ok`/`auth_fail`, ni `io_state`, ni `relay_set`, ni `config_update`, ni
`ota_update`** — ces six noms figuraient dans ce document avant la revue E4.5e ; aucun n'est émis.

Clés de `remote_ui_config_update` (dérivé,
`src/bin/calaos_server/RemoteUI/RemoteUIWebSocketHandler.cpp:457-512`) : `name`, `brightness`
(⚠️ **seulement s'il est réglé**, T3.74), `grid_height`, `grid_width`, les huit `screensaver_*`,
`pages`, `room`
(`name`/`type`/`hits`, seulement si la pièce est trouvée), et `io_items` — un tableau projeté par
`JsonApi::buildJsonIO(io, jio, IoProjection::DeviceConfig)` (`:502`).

⚠️ Fuseaux horaires : `screensaver_clock_timezone` et le `clock_timezone` des widgets Clock sont des
chaînes POSIX (`setenv("TZ")` côté écran). À l'envoi, le serveur calcule la valeur (dérivé,
`src/bin/calaos_server/RemoteUI/LegacyTimezone.h`), sans jamais modifier `io.xml` :

1. Si `screensaver_clock_timezone_iana` (ou, pour un widget, `clock_timezone_iana`) est présente et valide,
   elle prime et la clé POSIX stockée est ignorée. La chaîne POSIX est lue dans le pied du fichier TZif
   `/usr/share/zoneinfo/<IANA>` (`Europe/Paris` donne `CET-1CEST,M3.5.0,M10.5.0/3`), donc à jour avec le
   tzdata de l'image. Un nom qui sort de zoneinfo (`..`, chemin absolu), un fichier absent, v1 ou sans règle
   n'est pas une IANA valide. Une IANA valide est envoyée même si aucune clé POSIX n'existe.
   Pour un décalage sans zone IANA (`UTC-15`, `UTC+5:30`, `UTC13`), l'installeur écrit une pseudo-IANA
   `UTC[±]N[:MM]` (signe facultatif, comme en POSIX ; l'ouest s'écrit sans signe) : c'est déjà une chaîne POSIX (`UTC-15` = 15 h à l'est, `UTC13` = 13 h à l'ouest), envoyée
   telle quelle, sans l'inversion du point 2.
2. Sinon, la valeur POSIX stockée est réparée. Un décalage humain (`UTC+1`, `UTC-9:30`, `GMT+1`, écrit par un
   installeur antérieur à 9d85a26) que POSIX lit à l'envers devient `<+01>-1`, `<-0930>9:30`, et `UTC+0`
   devient `UTC0`. Les abréviations Qt écrites sans chevrons par l'installeur Windows 4.7
   (`UTC+1-1UTC+2,M3.5.0,M10.5.0/3`) sont entourées de chevrons (`<UTC+1>-1<UTC+2>,M3.5.0,M10.5.0/3`).
   Une chaîne POSIX valide et une valeur vide passent telles quelles.

Les noms de params sont ceux de l'API 5454, déclarés une seule fois par
`JsonApi::ioProjectionParams()` (`JsonApi.cpp:737`) : `id`, `name`, `type`, `hits`, `var_type`,
`visible`, `chauffage_id`, `rw`, `unit`, `gui_type`, `state`, `autoscenario_uid`, `step`, `io_type`,
`io_style`, `value_warning`. ⚠️ **La politique de valeur, elle, n'est pas la même que sur 5454** —
trois différences, et l'appareil ne négocie aucune version de protocole, donc aucune ne peut être
nivelée par le serveur seul ([T3.69](refactoring/T3.69.md)) :

| | 5454 | `io_items` |
|---|---|---|
| `state`, `var_type` | calculés depuis la valeur et le type de l'IO | lus comme des params — et aucun IO construit par le serveur n'en porte, donc l'écran n'en reçoit pas |
| param qui existe et est vide | émis (`"unit": ""`) | omis |
| `status_info` | objet imbriqué ajouté | jamais |

L'écran tient ses états de `remote_ui_io_states`, pas de sa configuration.

Une lumière avec température de couleur (voir [08_http_api.md](08_http_api.md)) ajoute à son
`io_items` `color_temp_min` et `color_temp_max`, entiers en kelvins ; la valeur et le mode
arrivent par `remote_ui_io_color_temp` puis par les `io_changed`. Message séparé parce que
`remote_ui_io_states` associe chaque id à une chaîne nue dans les firmwares livrés, qui ignorent
un type de message inconnu.

Clés de `remote_ui_fw_update_available` (dérivé,
`src/bin/calaos_server/RemoteUI/OtaFirmwareManager.cpp:301-311`) : `hardware_id`, `version`,
`checksum_sha256`, `download_url`, plus `release_notes` et `name` s'ils sont renseignés.

### Cycle de vie (T1.10)

- Jeton de vie : `std::shared_ptr<bool> handlerAlive` (dérivé,
  `src/bin/calaos_server/RemoteUI/RemoteUIWebSocketHandler.h:48`), invalidé en tête de destructeur
  (`…cpp:46`) avant le désenregistrement auprès du manager (`:53`).
- `buildJsonState()` peut différer son callback à cause de requêtes audio asynchrones : la
  complétion est gardée par le jeton, et la branche d'abandon **libère** le résultat dont elle
  détient la propriété — `json_decref(jret); //we own the result, avoid leaking it`
  (dérivé, `src/bin/calaos_server/RemoteUI/RemoteUIWebSocketHandler.cpp:358-369`).
- Parse de grille **non lançante** : `parseGridDimension()` borne à `[1, 1000]` et retombe sur
  3×3, pour qu'une valeur malformée venue de l'appareil ne remonte pas une exception dans la
  boucle d'événements (dérivé, `src/bin/calaos_server/RemoteUI/RemoteUIWebSocketHandler.h:99-107`,
  appelée `…cpp:270-271`).
- Une nouvelle connexion pour un appareil déjà connecté **ferme proprement l'ancienne**, avec le
  code de fermeture `1000` et la raison `replaced by new connection`
  (dérivé, `src/bin/calaos_server/RemoteUI/RemoteUIManager.cpp:414-415`) ; le retrait vérifie
  l'identité du pointeur pour ne pas déréférencer un handler déjà remplacé (`:429`).

✅ **Corrigé par [T3.68](refactoring/T3.68.md)** : `getRemoteUIConfigMessage()` lisait
`brightness` et `timeout` par un `std::stoi` nu sur des paramètres **ni déclarés ni défaultés**, et
l'exception, avalée par le `catch` de `processApi()`, était journalisée en « JSON parse error » —
l'appareil ne recevait **aucune** réponse `remote_ui_config`. Les deux passent maintenant par
`getTimeout()` (défaut **30**, corroboré par le micrologiciel, `main/calaos_protocol.h:137`).
⚠️ **`getBrightness()` (défaut 100) a été SUPPRIMÉ par [T3.74](refactoring/T3.74.md)** : ce défaut
contredisait le 80 de l'appareil et de la spécification de wire. `brightness` n'est plus posé que
lorsque le param est réglé et lisible (`RemoteUI::putBrightnessIfSet()`), et l'écran retombe sinon
sur sa propre valeur (dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:646-653`). Le `try` de `processApi()` est coupé en
deux : le parse garde son nom, le service du message est nommé
`unhandled failure while serving <msg>` (dérivé,
`src/bin/calaos_server/RemoteUI/RemoteUIWebSocketHandler.cpp:133-197`).

✅ **Corrigé par [T3.70](refactoring/T3.70.md)** : `LoadFromXml()` convertissait les attributs
`x`/`y` d'un `<calaos:widget>` par un `std::stoi` nu, et **aucun maillon du chemin de chargement
n'a de `try`** (`IOFactory::CreateIO()`, `Room::LoadFromXml()`, `Config::LoadConfigIO()`,
`main()`) — un `x=""` ou un `x="haut"` faisait **terminer le serveur avant sa boucle
d'événements**, emportant toute la configuration déclarée après. La lecture passe par
`Utils::from_string_or_keep()` : si la valeur n'est pas un entier entier, l'attribut reste
**absent** et le widget tombe dans le contrôle voisin qui écarte déjà tout widget sans
`type`/`x`/`y`. Chaque widget écarté est signalé sur le canal différé mail/push du chargement de
configuration (`Config::reportConfigAlert()`), avec l'écran, la page et le widget concernés
(dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:245-296`).

---

## RemoteUIOutputRelay

**Fichier :** [src/bin/calaos_server/IO/RemoteUI/RemoteUIOutputRelay.h](../src/bin/calaos_server/IO/RemoteUI/RemoteUIOutputRelay.h)

IO dérivant d'`OutputLight` (dérivé,
`src/bin/calaos_server/IO/RemoteUI/RemoteUIOutputRelay.h:29`), représentant un relais physique sur
l'appareil RemoteUI. Il se pilote donc comme n'importe quelle sortie lumière.

### Paramètres

(dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUIOutputRelay.cpp:37-38`)

| Paramètre | Type | Obligatoire | Description |
|---|---|---|---|
| `remote_ui_id` | string | oui | ID de l'IO RemoteUI parent |
| `relay_num` | int **1…99** | oui | Numéro du relais sur l'appareil (`1, 2, ...`) |

⚠️ **`relay_num` est indexé à partir de 1**, pas de 0 : le défaut du constructeur est `relay_num(1)`
(`:31-33`) et `paramAddInt` borne à `[1, 99]` (`:38`). Ce document indiquait « 0-based » avant la
revue E4.5e.

### Sens des flux

- **Commande → appareil** : `set_value_real(bool val)` émet
  `sendCommand(remote_ui_id, "remote_ui_set_relay", { { "relay", relay_num }, { "state", val } })`
  (dérivé, `…RemoteUIOutputRelay.cpp:47-52`).
- **Retour appareil → serveur** : le handler retrouve l'IO par le triplet
  `type == "RemoteUIOutputRelay"` + `remote_ui_id` + `relay_num`, puis appelle
  `updateStateFromDevice(state)` — qui met l'état à jour **sans reboucler** vers l'appareil
  (dérivé, `src/bin/calaos_server/RemoteUI/RemoteUIWebSocketHandler.cpp:325-332`). Si aucun IO ne
  correspond, un avertissement est journalisé (`:341-342`).

---

## OTA Firmware

**Fichiers :** [OtaFirmwareManager.h](../src/bin/calaos_server/RemoteUI/OtaFirmwareManager.h),
[OtaHttpHandler.h](../src/bin/calaos_server/RemoteUI/OtaHttpHandler.h),
[FirmwareManifest.h](../src/bin/calaos_server/RemoteUI/FirmwareManifest.h)

### Options de configuration

| Clé | Défaut | Rôle |
|---|---|---|
| `ota_enabled` | activé | Coupe tout le sous-système quand elle vaut autre chose que `true`/`1` |
| `ota_firmware_path` | `/usr/share/calaos/firmwares` | Racine des firmwares |
| `ota_rescan_interval` | 60 minutes | Période de re-scan |

(dérivé, `src/bin/calaos_server/RemoteUI/OtaFirmwareManager.cpp:37-38`, `:62-64`, `:73-80`,
`:84-85`.) Leur description de référence est dans
[16_config_options.md](16_config_options.md), générée depuis le registre.

### ⚠️ Intervalle de re-scan borné à 30 jours

(capturé, `src/bin/calaos_server/RemoteUI/OtaFirmwareManager.h:162-171`, intégral :)

```cpp
static uint64_t computeRescanIntervalMs(int minutes)
{
    static const uint64_t maxMs = 30ull * 24 * 60 * 60 * 1000; //30 days
    if (minutes < 1)
        minutes = 1;
    uint64_t ms = static_cast<uint64_t>(minutes) * 60ull * 1000ull;
    if (ms > maxMs)
        ms = maxMs;
    return ms;
}
```

Le calcul est fait en 64 bits et borné à **`[1 minute, 30 jours]`**. En `int`,
`minutes * 60 * 1000` débordait (UB) au-delà d'environ 35 791 minutes et pouvait produire une
période de minuterie **minuscule** (dérivé, `…OtaFirmwareManager.h:156-160`). La fonction est
inline dans l'en-tête exprès, pour être testable sans lier les objets du serveur.

### Découverte des firmwares

Un sous-répertoire par `hardware_id` sous la racine, chacun portant un `manifest.json` ; le nom du
répertoire doit être égal au `hardware_id` du manifeste, et le checksum est vérifié dès le scan
(dérivé, `src/bin/calaos_server/RemoteUI/OtaFirmwareManager.cpp:225`, `:246-252`, `:255-259`).

Champs de `manifest.json` (dérivé,
`src/bin/calaos_server/RemoteUI/FirmwareManifest.cpp:60-109` et `FirmwareManifest.h:69-85`) :

| Clé JSON | Obligatoire |
|---|---|
| `schema_version` | oui |
| `version` | oui |
| `hardware_id` | oui |
| `firmware_file` | oui |
| `checksum_sha256` | oui |
| `name`, `description`, `release_date`, `release_notes`, `metadata` | non |

⚠️ **Il n'y a pas de champ URL** dans le manifeste : l'URL de téléchargement est synthétisée —
`"/api/v3/ota/firmware/" + hardware_id + "/download"`
(dérivé, `src/bin/calaos_server/RemoteUI/OtaFirmwareManager.cpp:305`).

⚠️ **La décision de mise à jour est une simple inégalité de chaînes**, pas une comparaison
sémantique de versions : `if (firmware->getVersion() == currentVersion)` → pas de mise à jour
(dérivé, `src/bin/calaos_server/RemoteUI/OtaFirmwareManager.cpp:295-299`). Un « downgrade » est
donc proposé comme une mise à jour.

### Offre retenue tant que le serveur n'est pas stable

Une mise à jour calaos-os qui contient à la fois `calaos-server` et un firmware RemoteUI
redémarre le serveur pendant que les écrans téléchargent l'image qu'il vient de leur proposer.
L'offre est donc retenue :

- 60 s après le démarrage du serveur (`src/bin/calaos_server/RemoteUI/OtaFirmwareManager.cpp:153`) ;
- 120 s après un `POST /api/v3/ota/rescan`, la requête du `postinst` du paquet firmware, qui
  tourne au milieu de la transaction apt (`src/bin/calaos_server/RemoteUI/OtaFirmwareManager.cpp:160`).
  Le nouveau firmware est servi tout de suite, seule l'offre attend ; chaque requête repousse
  la fin de la retenue.

Un écran qui se connecte pendant la retenue n'est pas oublié : l'offre est envoyée sans qu'il
ait à se reconnecter, à tous les écrans connectés, à la fin de la retenue
(`src/bin/calaos_server/RemoteUI/OtaFirmwareManager.cpp:175`). Côté firmware, un
téléchargement interrompu est abandonné sans rendre la partition amorçable puis retenté avec un
délai croissant (dépôt calaos_remote_ui, `main/ota_download.cpp`, `main/ota_manager.cpp`).

### Endpoints HTTP

Préfixe `/api/v3/ota/` (dérivé, `src/bin/calaos_server/RemoteUI/OtaHttpHandler.cpp:47-48`) :

| Méthode + chemin | Auth | Réponse |
|---|---|---|
| `POST /api/v3/ota/rescan` | **localhost seulement** | `{"success":…, "message":"Firmware rescan completed", "firmware_count":…}` |
| `GET /api/v3/ota/firmware/{hardware_id}/download` | HMAC | Le binaire, `Content-Type: application/octet-stream`, en-tête `X-Checksum-SHA256` |

(dérivé, `src/bin/calaos_server/RemoteUI/OtaHttpHandler.cpp:68-71`, `:75-105`, `:153-159`,
`:166-168`, `:224-227`.)

Autres réponses : OTA désactivé → `503 OTA_DISABLED` (`:61`) ; chemin inconnu sous le préfixe →
`404 NOT_FOUND` (`:108`) ; URL de téléchargement malformée → `400 INVALID_URL` (`:89`) ;
identifiant matériel refusé par la garde anti-traversée → `400 INVALID_HARDWARE_ID` (`:100`).
Corps d'erreur : `{"success": false, "error": {"code": …, "message": …}}` (`:202-205`).

Le firmware est **streamé** par blocs de 64 Kio, et non chargé en mémoire d'un bloc
(dérivé, `src/bin/calaos_server/RemoteUI/OtaHttpHandler.cpp:235-252`).

---

## Provisioning

**Fichier :** [src/bin/calaos_server/RemoteUI/RemoteUIProvisioningHandler.h](../src/bin/calaos_server/RemoteUI/RemoteUIProvisioningHandler.h)

Préfixe `/api/v3/provision/`, **une seule route** : `POST /api/v3/provision/request` — tout le
reste répond `404 Endpoint not found` (dérivé,
`src/bin/calaos_server/RemoteUI/RemoteUIProvisioningHandler.cpp:56-57`, `:69-76`).

### Requête

Clés obligatoires : `code` (chaîne) et `device_info` (objet), lequel doit porter `type` et
`mac_address` (dérivé, `…RemoteUIProvisioningHandler.cpp:258-271`).

⚠️ **La spec dit `provisioning_code`, le code lit `code`**
(`remote-ui.md:43-46` contre `RemoteUIProvisioningHandler.cpp:117` et `:258`).

Les clés de `device_info` réellement consommées, et le paramètre d'IO où chacune atterrit
(dérivé, `…RemoteUIProvisioningHandler.cpp:173-185`) : `hardware_id` → `device_type`,
`manufacturer` → `device_manufacturer`, `platform` → `device_platform`, `version` →
`device_version`, `mac_address` → `mac_address`.

### Réponse

(dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:477-496`)

```json
{
  "status": "accepted",
  "device_id": "…",
  "auth_token": "…",
  "device_secret": "…",
  "server_config": { "websocket_url": "…", "sync_interval": 1000 },
  "remote_ui_config": { "name": "…", "pages": [ … ] }
}
```

En cas d'échec : `{"status": "error", "error": "…"}`
(dérivé, `…RemoteUIProvisioningHandler.cpp:246-248`).

⚠️ **Aucun identifiant Wi-Fi n'est jamais renvoyé** — ce document l'affirmait avant la revue
E4.5e ; les six clés ci-dessus sont la réponse complète.

⚠️ **`websocket_url` est codée en dur sur localhost** (dérivé,
`src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:613`) :

```cpp
server_config["websocket_url"] = "ws://localhost:5454/api/v3/remote_ui/ws";
```

Un appareil provisionné se retrouve donc pointé sur `localhost`, ce qui est faux en déploiement
réel. Défaut connu, consigné dans `docs/refactoring/FINDINGS.md`, **non corrigé**.

Token et secret font 32 octets aléatoires encodés en 64 caractères hexadécimaux
(dérivé, `…RemoteUIProvisioningHandler.cpp:400`, `:410`, `:416-421` et
`src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:477-496`). La configuration est persistée par
`Config::Instance().SaveConfigIO()` (`…ProvisioningHandler.cpp:208`). Si elle ne l'est pas, le
serveur répond 500 et ne donne aucun identifiant : un panneau qui les aurait reçus se croirait
provisionné, et un redémarrage les ferait oublier au serveur. Ils restent en mémoire, sur le
`RemoteUI`, et une nouvelle demande avec le même code rend ceux-là, une fois écrits. Une écriture
ratée est journalisée ; sous le gel, le 500 part sans ligne d'erreur, car un panneau en attente
redemande toutes les 10 s.

### Anti-abus

(dérivé, `src/bin/calaos_server/RemoteUI/RemoteUIProvisioningHandler.cpp:39-42`)

| Constante | Valeur |
|---|---|
| `RATE_LIMIT_SECONDS` | 10 |
| `MAX_CODES_PER_IP` | 10 |
| `TRACKING_WINDOW_SECONDS` | 3600 |
| `BLACKLIST_DURATION_SECONDS` | 3600 |

Réponses associées : `429 Too many requests or blacklisted` (`:133`),
`413 Request body too large` (`:96`), `413 Device info fields too long` (`:124`),
`404 Invalid provisioning code` (`:165`),
`500 Internal server error - configuration not written` (écriture ratée ou gel en cours, voir plus
haut ; la limite de 10 s s'applique à la nouvelle demande).

---

## HMACAuthenticator

**Fichier :** [src/bin/calaos_server/RemoteUI/HMACAuthenticator.h](../src/bin/calaos_server/RemoteUI/HMACAuthenticator.h)

Utilitaires d'authentification : extraction et normalisation des en-têtes
(`WebSocketHeaders::parse`, `findHeader`), génération de nonce (32 octets `RAND_bytes`),
décodage hexadécimal, et `constantTimeHexEquals()`.

⚠️ **Le sens de la dépendance est l'inverse de ce que ce document affirmait** : ce n'est pas
`RemoteUIManager` qui utilise `HMACAuthenticator`, c'est `HMACAuthenticator` qui appelle
`RemoteUIManager::Instance().validateAuthenticationWithReason(...)`
(dérivé, `src/bin/calaos_server/RemoteUI/HMACAuthenticator.cpp:84`). Le calcul du HMAC lui-même
vit dans `RemoteUI::validateHMAC()`
(dérivé, `src/bin/calaos_server/IO/RemoteUI/RemoteUI.cpp:408-430`).

---

## AuthFailureReason

**Fichier :** [src/bin/calaos_server/RemoteUI/AuthFailureReason.h](../src/bin/calaos_server/RemoteUI/AuthFailureReason.h)

Sept valeurs, avec leur chaîne et leur statut HTTP (dérivé,
`src/bin/calaos_server/RemoteUI/AuthFailureReason.h:31-40`, `:43-62`, `:65-86`) :

| Énumérateur | Chaîne | HTTP |
|---|---|---|
| `Success` | `success` | 200 |
| `MissingHeaders` | `missing_headers` | 400 |
| `InvalidToken` | `invalid_token` | 401 |
| `InvalidTimestamp` | `invalid_timestamp` | 401 |
| `InvalidNonce` | `invalid_nonce` | 401 |
| `InvalidHMAC` | `invalid_hmac` | 403 |
| `RateLimited` | `rate_limited` | 429 |
| *(défaut)* | `unknown_error` | 401 |

⚠️ **Ce n'est pas renvoyé dans un message `auth_fail`** — ce message n'existe pas. La valeur part
dans la **réponse HTTP d'échec du handshake WebSocket**, sous la clé `error` du corps JSON
(dérivé, `src/bin/calaos_server/WebSocket.cpp:297-337`).

---

## Écarts spec / code

Le document de spécification en arbre
[src/bin/calaos_server/RemoteUI/remote-ui.md](../src/bin/calaos_server/RemoteUI/remote-ui.md)
diverge du code sur trois points, vérifiés au source :

1. **`device_info` en XML** : la spec décrit des enfants
   `<calaos:param name=… value=…/>` (`remote-ui.md:558-564`) ; le code écrit et lit des
   **attributs** (`IO/RemoteUI/RemoteUI.cpp:164-165`, `:268-269`).
2. **Emplacement des appareils** : la spec les place dans une section `<calaos:remote_uis>` sous
   `<calaos:home>` (`remote-ui.md:548-550`) ; le chargeur lit `<calaos:remote_ui>` comme enfant d'une
   **pièce** (`Room.cpp:175`).
3. **Clé du code de provisioning** : `provisioning_code` dans la spec (`remote-ui.md:43-46`), `code`
   dans le code (`RemoteUIProvisioningHandler.cpp:117`, `:258`).

Une quatrième incohérence est **interne au code** : la chaîne de type d'IO cherchée n'est pas la
même partout — `RemoteUIManager` accepte `"RemoteUI"` ou `"remote_ui_output"`
(`RemoteUIManager.cpp:90-91`, `:117-118`) tandis que le handler de provisioning accepte
`"RemoteUI"` ou `"remote_ui"` (`RemoteUIProvisioningHandler.cpp:151`). `REGISTER_IO(RemoteUI)`
(`IO/RemoteUI/RemoteUI.cpp:121`) fixe la valeur réelle à **`"RemoteUI"`**, donc les branches
alternatives sont mortes.

Ces quatre écarts sont consignés dans `docs/refactoring/FINDINGS.md` ; ils sont **hors périmètre**
de la mise à jour documentaire.

---

## Tests

| Suite | Couvre |
|---|---|
| [tests/core/RemoteUIDeviceInfo_test.cpp](../tests/core/RemoteUIDeviceInfo_test.cpp) | T3.15, 4 tests : `DeviceInfoSurvivesSaveAndReload` (`:167`), `LegacyDeviceInfoUnderRoomIsAdoptedAndRewritten` (`:203`), `LegacyOrphanGoesToItsOwnDeviceOnly` (`:234`), `NoDeviceInfoWritesNoElement` (`:264`). Le fixture vérifie **le placement** : il cherche `calaos:device_info` et exige que son parent soit `calaos:remote_ui` (`:129`, `:257`) |
| [tests/RemoteUIHmac_test.cpp](../tests/RemoteUIHmac_test.cpp) | 8 tests sur les helpers d'auth inline : MAC correct accepté, hexadécimal majuscule accepté, MAC divergent rejeté, **inversion d'un seul bit** rejetée, longueur incorrecte rejetée, hexadécimal malformé rejeté (`:83-137`), aller-retour `hexDecode` (`:151`), `findHeader` exact/minuscule/absent (`:173`) |
| [tests/RemoteUIOtaLifecycle_test.cpp](../tests/RemoteUIOtaLifecycle_test.cpp) | 9 tests T1.10 : `parseGridDimension` sur valeurs valides, malformées (sans lever), à ordures en fin de chaîne, hors bornes (`:54-79`) ; `computeRescanIntervalMs` nominal, borne basse, **absence de débordement signé au-delà de la limite int32**, borne haute à 30 jours, jamais zéro (`:90-120`) |

⚠️ Les corrections d'usage-après-libération de T1.10 **ne sont pas testables unitairement** sans
boucle d'événements ; elles sont couvertes par revue de code et scénarios AddressSanitizer
(dérivé, `tests/RemoteUIOtaLifecycle_test.cpp:33-36`).
