#include <obs-module.h>
#include <obs-frontend-api.h>

#include <QApplication>
#include <QInputDialog>
#include <QRegularExpression>
#include <QSettings>
#include <QString>
#include <QUuid>

#include <browser-panel.hpp>
#include <docks/BrowserDock.hpp>
#include <util/config-file.h>

#include <string>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-shared-chat-highlighter", "en-US")

namespace {
constexpr auto *kDockId = "bsttc_twitch_chat";
constexpr auto *kSettingsGroup = "bsttc";

BrowserDock *dock = nullptr;

QString normalizedLogin(QString value)
{
	value = value.trimmed().toLower();
	if (value.startsWith(u'#'))
		value.remove(0, 1);
	return value;
}

QString configString(config_t *config, const char *section, const char *name)
{
	if (!config)
		return {};

	const char *value = config_get_string(config, section, name);
	return value ? QString::fromUtf8(value) : QString();
}

QString obsTwitchLogin()
{
	const char *sections[] = {"Twitch", "Twitch - RTMPS", "Twitch VOD Track"};
	config_t *configs[] = {
		obs_frontend_get_user_config(),
		obs_frontend_get_app_config(),
		obs_frontend_get_profile_config(),
	};

	for (config_t *config : configs) {
		for (const char *section : sections) {
			const QString value = configString(config, section, "Name");
			if (!value.isEmpty())
				return normalizedLogin(value);
		}
	}

	return {};
}

QString configuredChannel()
{
	QSettings settings;
	settings.beginGroup(kSettingsGroup);
	QString channel = normalizedLogin(settings.value("channel").toString());
	settings.endGroup();

	if (!channel.isEmpty())
		return channel;

	return obsTwitchLogin();
}

void saveChannel(const QString &channel)
{
	QSettings settings;
	settings.beginGroup(kSettingsGroup);
	settings.setValue("channel", normalizedLogin(channel));
	settings.endGroup();
}

std::string twitchHighlightScript()
{
	return R"JS(
(() => {
  const STYLE_ID = 'bsttc-shared-chat-style';
  const HIGHLIGHT_CLASS = 'bsttc-from-this-channel';
  const pending = [];
  const maxPending = 80;

  function installStyle() {
    if (document.getElementById(STYLE_ID)) return;
    const style = document.createElement('style');
    style.id = STYLE_ID;
    style.textContent = `
      .${HIGHLIGHT_CLASS},
      .${HIGHLIGHT_CLASS} * {
        font-weight: 800 !important;
      }
    `;
    document.documentElement.appendChild(style);
  }

  function unescapeTagValue(value) {
    return String(value || '')
      .replace(/\\s/g, ' ')
      .replace(/\\:/g, ';')
      .replace(/\\r/g, '\r')
      .replace(/\\n/g, '\n');
  }

  function parseTags(line) {
    const tags = Object.create(null);
    if (!line || line[0] !== '@') return tags;
    const end = line.indexOf(' ');
    if (end < 0) return tags;
    for (const part of line.slice(1, end).split(';')) {
      const eq = part.indexOf('=');
      if (eq < 0) {
        tags[part] = '';
      } else {
        tags[part.slice(0, eq)] = unescapeTagValue(part.slice(eq + 1));
      }
    }
    return tags;
  }

  function parsePrivmsg(line) {
    if (!line || !line.includes(' PRIVMSG ')) return null;
    const tags = parseTags(line);
    const marker = ' :';
    const markerIndex = line.indexOf(marker, line.indexOf(' PRIVMSG '));
    const message = markerIndex >= 0 ? line.slice(markerIndex + marker.length) : '';
    const login = (tags['display-name'] || '').toLowerCase();
    const roomId = tags['room-id'] || '';
    const sourceRoomId = tags['source-room-id'] || roomId;
    if (!message || !roomId || !sourceRoomId) return null;
    return { login, message, fromThisChannel: sourceRoomId === roomId, time: Date.now() };
  }

  function remember(line) {
    const parsed = parsePrivmsg(line);
    if (!parsed || !parsed.fromThisChannel) return;
    pending.push(parsed);
    while (pending.length > maxPending) pending.shift();
  }

  function textOf(el) {
    return (el.textContent || '').replace(/\s+/g, ' ').trim();
  }

  function markMatchingLine(el) {
    if (!el || el.nodeType !== 1 || el.classList.contains(HIGHLIGHT_CLASS)) return;
    const line = el.matches('[data-a-target="chat-line-message"]')
      ? el
      : el.querySelector?.('[data-a-target="chat-line-message"]');
    if (!line) return;

    const lineText = textOf(line);
    const now = Date.now();
    for (let i = pending.length - 1; i >= 0; --i) {
      const item = pending[i];
      if (now - item.time > 15000) {
        pending.splice(i, 1);
        continue;
      }
      if (lineText.includes(item.message)) {
        line.classList.add(HIGHLIGHT_CLASS);
        pending.splice(i, 1);
        return;
      }
    }
  }

  function observeChat() {
    const observer = new MutationObserver((mutations) => {
      for (const mutation of mutations) {
        for (const node of mutation.addedNodes) {
          markMatchingLine(node);
        }
      }
    });
    observer.observe(document.documentElement, { childList: true, subtree: true });
    document.querySelectorAll('[data-a-target="chat-line-message"]').forEach(markMatchingLine);
  }

  function hookWebSocket() {
    if (window.__bsttcWebSocketHooked || !window.WebSocket) return;
    window.__bsttcWebSocketHooked = true;
    const NativeWebSocket = window.WebSocket;

    function PatchedWebSocket(...args) {
      const socket = new NativeWebSocket(...args);
      socket.addEventListener('message', (event) => {
        const data = event.data;
        if (typeof data !== 'string') return;
        for (const line of data.split(/\r?\n/)) {
          remember(line);
        }
      });
      return socket;
    }

    PatchedWebSocket.prototype = NativeWebSocket.prototype;
    Object.setPrototypeOf(PatchedWebSocket, NativeWebSocket);
    window.WebSocket = PatchedWebSocket;
  }

  installStyle();
  hookWebSocket();
  observeChat();

  try {
    localStorage.setItem('twilight.theme', window.matchMedia?.('(prefers-color-scheme: dark)').matches ? '1' : '0');
  } catch (_) {}
})();
)JS";
}

bool openChatDock()
{
	if (!QApplication::instance()) {
		blog(LOG_WARNING, "[bsttc] Qt application instance not available");
		return false;
	}

	if (!cef) {
		blog(LOG_WARNING, "[bsttc] OBS browser/CEF is not available");
		return false;
	}

	QString channel = configuredChannel();
	if (channel.isEmpty()) {
		bool ok = false;
		channel = QInputDialog::getText(nullptr, "BSTTC", "Twitch-Kanal:", QLineEdit::Normal, QString(), &ok);
		channel = normalizedLogin(channel);
		if (!ok || channel.isEmpty())
			return false;
		saveChannel(channel);
	}

	if (dock) {
		dock->show();
		dock->raise();
		return true;
	}

	const std::string url = "https://www.twitch.tv/popout/" + channel.toStdString() + "/chat";

	dock = new BrowserDock("BSTTC Twitch Chat");
	dock->setObjectName(kDockId);
	dock->resize(340, 620);
	dock->setMinimumSize(240, 320);
	dock->setWindowTitle("BSTTC Twitch Chat");
	dock->setAllowedAreas(Qt::AllDockWidgetAreas);

	QCefWidget *browser = cef->create_widget(dock, url, panel_cookies);
	browser->setStartupScript(twitchHighlightScript());
	dock->SetWidget(browser);

	if (!obs_frontend_add_custom_qdock(kDockId, dock)) {
		delete dock;
		dock = nullptr;
		blog(LOG_WARNING, "[bsttc] Could not add browser dock");
		return false;
	}

	dock->show();
	return true;
}

void openChatDockCallback(void *)
{
	openChatDock();
}
} // namespace

bool obs_module_load(void)
{
	obs_frontend_add_tools_menu_item("BSTTC Twitch Chat", openChatDockCallback, nullptr);
	openChatDock();
	blog(LOG_INFO, "[bsttc] loaded");
	return true;
}

void obs_module_unload(void)
{
	obs_frontend_remove_dock(kDockId);
	dock = nullptr;
	blog(LOG_INFO, "[bsttc] unloaded");
}

const char *obs_module_name(void)
{
	return "BSTTC - Better Stream Together Twitch Chat-Plugin for OBS";
}

const char *obs_module_description(void)
{
	return "Adds an OBS browser dock with Twitch's native chat and highlights Shared Chat messages from the current channel.";
}
