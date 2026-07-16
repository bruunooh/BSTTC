#include <obs-module.h>
#include <obs-frontend-api.h>

#include <QApplication>
#include <QDir>
#include <QInputDialog>
#include <QLineEdit>
#include <QResizeEvent>
#include <QSettings>
#include <QShowEvent>
#include <QStandardPaths>
#include <QString>
#include <QTimer>
#include <QWidget>
#include <util/config-file.h>

#ifdef _WIN32
#include <windows.h>
#include <wrl.h>
#include <WebView2.h>
#endif

#include <string>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-shared-chat-highlighter", "en-US")

namespace {
constexpr auto *kDockId = "bsttc_twitch_chat";
constexpr auto *kSettingsGroup = "bsttc";
constexpr auto *kHighlightClass = "bsttc-from-this-channel";

class WebViewChatWidget final : public QWidget {
public:
	explicit WebViewChatWidget(const QString &channel, QWidget *parent = nullptr) : QWidget(parent), channel(channel)
	{
		setAttribute(Qt::WA_NativeWindow);
		setMinimumSize(240, 320);
	}

	~WebViewChatWidget() override
	{
#ifdef _WIN32
		webview.Reset();
		controller.Reset();
		environment.Reset();
#endif
	}

	void setChannelName(const QString &channelName)
	{
		channel = channelName;
#ifdef _WIN32
		if (webview) {
			const std::wstring url = chatUrl();
			webview->Navigate(url.c_str());
		}
#endif
	}

	void testHighlight(int remainingAttempts = 10)
	{
#ifdef _WIN32
		if (!webview) {
			if (remainingAttempts > 0)
				QTimer::singleShot(300, this, [this, remainingAttempts]() { testHighlight(remainingAttempts - 1); });
			return;
		}

		const QString script = QString::fromUtf8(R"JS(
(() => {
  const HIGHLIGHT_CLASS = '%1';
  let style = document.getElementById('bsttc-test-highlight-style');
  if (!style) {
    style = document.createElement('style');
    style.id = 'bsttc-test-highlight-style';
    style.textContent = `
      .${HIGHLIGHT_CLASS},
      .${HIGHLIGHT_CLASS} * {
        font-weight: 800 !important;
      }
    `;
    document.documentElement.appendChild(style);
  }

  const lines = Array.from(document.querySelectorAll('[data-a-target="chat-line-message"]'));
  const line = lines.at(-1);
  if (line) {
    line.classList.add(HIGHLIGHT_CLASS);
    line.scrollIntoView({ block: 'nearest' });
    return 'highlighted';
  }

  let notice = document.getElementById('bsttc-test-notice');
  if (!notice) {
    notice = document.createElement('div');
    notice.id = 'bsttc-test-notice';
    notice.style.cssText = 'position:fixed;left:12px;right:12px;bottom:12px;z-index:999999;padding:10px 12px;border-radius:6px;background:#9147ff;color:#fff;font:600 13px Arial,sans-serif;text-align:center;';
    document.body.appendChild(notice);
  }
  notice.textContent = 'BSTTC Test: Schreibe zuerst eine Chatnachricht, dann erneut testen.';
  setTimeout(() => notice.remove(), 4500);
  return 'no-lines';
})();
)JS")
					       .arg(QString::fromUtf8(kHighlightClass));
		const std::wstring wideScript = script.toStdWString();
		webview->ExecuteScript(wideScript.c_str(), nullptr);
#endif
	}

protected:
	void showEvent(QShowEvent *event) override
	{
		QWidget::showEvent(event);
		QTimer::singleShot(0, this, [this]() { initialize(); });
	}

	void resizeEvent(QResizeEvent *event) override
	{
		QWidget::resizeEvent(event);
		updateBounds();
	}

private:
	QString channel;
	bool initializing = false;
	bool initialized = false;

#ifdef _WIN32
	Microsoft::WRL::ComPtr<ICoreWebView2Environment> environment;
	Microsoft::WRL::ComPtr<ICoreWebView2Controller> controller;
	Microsoft::WRL::ComPtr<ICoreWebView2> webview;
#endif

	std::wstring webviewUserDataFolder() const
	{
		QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
		if (path.isEmpty())
			path = QDir::tempPath();
		path += "/BSTTC/WebView2";
		QDir().mkpath(path);
		return path.toStdWString();
	}

	std::wstring chatUrl() const
	{
		const QString url = "https://www.twitch.tv/popout/" + channel + "/chat";
		return url.toStdWString();
	}

	std::wstring startupScript() const
	{
		const char *script = R"JS(
(() => {
  const STYLE_ID = 'bsttc-shared-chat-style';
  const HIGHLIGHT_CLASS = '%1';
  const pending = [];
  const maxPending = 120;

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
    const markerIndex = line.indexOf(' :', line.indexOf(' PRIVMSG '));
    const message = markerIndex >= 0 ? line.slice(markerIndex + 2) : '';
    const roomId = tags['room-id'] || '';
    const sourceRoomId = tags['source-room-id'] || roomId;
    if (!message || !roomId || !sourceRoomId) return null;
    return { message, fromThisChannel: sourceRoomId === roomId, time: Date.now() };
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

  function candidateLine(node) {
    if (!node || node.nodeType !== 1) return null;
    if (node.matches?.('[data-a-target="chat-line-message"]')) return node;
    return node.querySelector?.('[data-a-target="chat-line-message"]') || null;
  }

  function markMatchingLine(node) {
    const line = candidateLine(node);
    if (!line || line.classList.contains(HIGHLIGHT_CLASS)) return;

    const lineText = textOf(line);
    const now = Date.now();
    for (let i = pending.length - 1; i >= 0; --i) {
      const item = pending[i];
      if (now - item.time > 20000) {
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
        if (typeof event.data !== 'string') return;
        for (const line of event.data.split(/\r?\n/)) remember(line);
      });
      return socket;
    }

    PatchedWebSocket.prototype = NativeWebSocket.prototype;
    Object.setPrototypeOf(PatchedWebSocket, NativeWebSocket);
    window.WebSocket = PatchedWebSocket;
  }

  function boot() {
    installStyle();
    hookWebSocket();
    observeChat();
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', boot, { once: true });
  } else {
    boot();
  }
})();
)JS";
		return QString::fromUtf8(script).arg(QString::fromUtf8(kHighlightClass)).toStdWString();
	}

	void initialize()
	{
#ifdef _WIN32
		if (initialized || initializing)
			return;

		initializing = true;
		const HRESULT coInitResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
		if (FAILED(coInitResult) && coInitResult != RPC_E_CHANGED_MODE) {
			initializing = false;
			blog(LOG_WARNING, "[bsttc] COM initialization failed: 0x%08lx",
			     static_cast<unsigned long>(coInitResult));
			return;
		}

		const std::wstring userData = webviewUserDataFolder();
		HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
			nullptr, userData.c_str(), nullptr,
			Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
				[this](HRESULT result, ICoreWebView2Environment *createdEnvironment) -> HRESULT {
					if (FAILED(result) || !createdEnvironment) {
						initializing = false;
						blog(LOG_WARNING, "[bsttc] WebView2 environment creation failed: 0x%08lx",
						     static_cast<unsigned long>(result));
						return S_OK;
					}

					environment = createdEnvironment;
					HWND parentHwnd = reinterpret_cast<HWND>(winId());
					environment->CreateCoreWebView2Controller(
						parentHwnd,
						Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
							[this](HRESULT controllerResult, ICoreWebView2Controller *createdController) -> HRESULT {
								if (FAILED(controllerResult) || !createdController) {
									initializing = false;
									blog(LOG_WARNING, "[bsttc] WebView2 controller creation failed: 0x%08lx",
									     static_cast<unsigned long>(controllerResult));
									return S_OK;
								}

								controller = createdController;
								controller->get_CoreWebView2(&webview);
								updateBounds();

								if (webview) {
									const std::wstring script = startupScript();
									webview->AddScriptToExecuteOnDocumentCreated(script.c_str(), nullptr);
									const std::wstring url = chatUrl();
									webview->Navigate(url.c_str());
								}

								initialized = true;
								initializing = false;
								return S_OK;
							})
							.Get());

					return S_OK;
				})
				.Get());

		if (FAILED(hr)) {
			initializing = false;
			blog(LOG_WARNING, "[bsttc] WebView2 startup failed: 0x%08lx", static_cast<unsigned long>(hr));
		}
#endif
	}

	void updateBounds()
	{
#ifdef _WIN32
		if (!controller)
			return;

		RECT bounds = {0, 0, width(), height()};
		controller->put_Bounds(bounds);
#endif
	}
};

QWidget *dock = nullptr;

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

QString configuredChannel(bool prompt)
{
	QSettings settings;
	settings.beginGroup(kSettingsGroup);
	QString channel = normalizedLogin(settings.value("channel").toString());
	settings.endGroup();

	if (channel.isEmpty())
		channel = obsTwitchLogin();

	if (channel.isEmpty() && prompt) {
		bool ok = false;
		channel = QInputDialog::getText(nullptr, "BSTTC", "Twitch-Kanal:", QLineEdit::Normal, QString(), &ok);
		channel = normalizedLogin(channel);
		if (!ok)
			channel.clear();
	}

	if (!channel.isEmpty()) {
		settings.beginGroup(kSettingsGroup);
		settings.setValue("channel", channel);
		settings.endGroup();
	}

	return channel;
}

bool openChatDock(bool prompt)
{
	if (!QApplication::instance()) {
		blog(LOG_WARNING, "[bsttc] Qt application instance not available");
		return false;
	}

	if (dock) {
		dock->show();
		dock->raise();
		return true;
	}

	const QString channel = configuredChannel(prompt);
	if (channel.isEmpty())
		return false;

	dock = new WebViewChatWidget(channel);
	dock->setObjectName(kDockId);
	dock->resize(340, 620);
	dock->setWindowTitle("BSTTC Twitch Chat");
	QObject::connect(dock, &QObject::destroyed, [](QObject *object) {
		if (object == dock)
			dock = nullptr;
	});

	if (!obs_frontend_add_dock_by_id(kDockId, "BSTTC Twitch Chat", dock)) {
		delete dock;
		dock = nullptr;
		blog(LOG_WARNING, "[bsttc] Could not add dock");
		return false;
	}

	dock->show();
	return true;
}

void openChatDockCallback(void *)
{
	openChatDock(true);
}

void setChannelCallback(void *)
{
	QSettings settings;
	settings.beginGroup(kSettingsGroup);
	const QString current = settings.value("channel").toString();
	settings.endGroup();

	bool ok = false;
	const QString channel =
		normalizedLogin(QInputDialog::getText(nullptr, "BSTTC", "Twitch-Kanal:", QLineEdit::Normal, current, &ok));
	if (!ok || channel.isEmpty())
		return;

	settings.beginGroup(kSettingsGroup);
	settings.setValue("channel", channel);
	settings.endGroup();

	if (dock) {
		static_cast<WebViewChatWidget *>(dock)->setChannelName(channel);
		dock->show();
		dock->raise();
		return;
	}

	openChatDock(false);
}

void testHighlightCallback(void *)
{
	if (!dock && !openChatDock(true))
		return;

	static_cast<WebViewChatWidget *>(dock)->testHighlight();
}
} // namespace

bool obs_module_load(void)
{
#ifndef _WIN32
	blog(LOG_WARNING, "[bsttc] WebView2 dock is Windows-only");
	return false;
#else
	obs_frontend_add_tools_menu_item("BSTTC Twitch Chat", openChatDockCallback, nullptr);
	obs_frontend_add_tools_menu_item("BSTTC Kanal festlegen", setChannelCallback, nullptr);
	obs_frontend_add_tools_menu_item("BSTTC Test-Hervorhebung", testHighlightCallback, nullptr);
	blog(LOG_INFO, "[bsttc] loaded");
	return true;
#endif
}

void obs_module_unload(void)
{
	if (dock)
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
	return "Adds a native OBS dock hosting Twitch's real web chat in WebView2 and highlights Shared Chat messages from the current channel.";
}
