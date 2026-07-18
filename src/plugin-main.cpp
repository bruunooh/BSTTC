#include <obs-module.h>
#include <obs-frontend-api.h>

#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFont>
#include <QFormLayout>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPen>
#include <QPushButton>
#include <QResizeEvent>
#include <QSettings>
#include <QShowEvent>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QtGlobal>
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
constexpr auto *kStyleElementId = "bsttc-shared-chat-style";
constexpr int kAutoLoadDelayMs = 10000;
constexpr int kAutoLoadCrashGuardClearMs = 60000;
bool webViewStartupAllowed = false;

struct HighlightStyle {
	bool bold = true;
	bool italic = false;
	int fontSizePercent = 100;
	bool useTextColor = false;
	QString textColor = "#ffffff";
	bool useBackgroundColor = false;
	QString backgroundColor = "#9147ff";
	bool useOutline = false;
	QString outlineColor = "#000000";
	int outlinePixels = 1;
};

bool validColor(const QString &value)
{
	return QColor(value).isValid();
}

HighlightStyle defaultHighlightStyle()
{
	return {};
}

QString settingsFilePath()
{
	QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
	if (path.isEmpty())
		path = QDir::tempPath();
	path += "/BSTTC";
	QDir().mkpath(path);
	return path + "/settings.ini";
}

HighlightStyle loadHighlightStyle()
{
	HighlightStyle style = defaultHighlightStyle();
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.beginGroup(kSettingsGroup);
	settings.beginGroup("highlight");

	style.bold = settings.value("bold", style.bold).toBool();
	style.italic = settings.value("italic", style.italic).toBool();
	style.fontSizePercent = settings.value("fontSizePercent", style.fontSizePercent).toInt();
	style.fontSizePercent = qBound(80, style.fontSizePercent, 180);
	style.useTextColor = settings.value("useTextColor", style.useTextColor).toBool();
	style.textColor = settings.value("textColor", style.textColor).toString();
	style.useBackgroundColor = settings.value("useBackgroundColor", style.useBackgroundColor).toBool();
	style.backgroundColor = settings.value("backgroundColor", style.backgroundColor).toString();
	style.useOutline = settings.value("useOutline", style.useOutline).toBool();
	style.outlineColor = settings.value("outlineColor", style.outlineColor).toString();
	style.outlinePixels = settings.value("outlinePixels", style.outlinePixels).toInt();
	style.outlinePixels = qBound(1, style.outlinePixels, 4);

	settings.endGroup();
	settings.endGroup();

	if (!validColor(style.textColor))
		style.textColor = "#ffffff";
	if (!validColor(style.backgroundColor))
		style.backgroundColor = "#9147ff";
	if (!validColor(style.outlineColor))
		style.outlineColor = "#000000";

	return style;
}

void saveHighlightStyle(const HighlightStyle &style)
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.beginGroup(kSettingsGroup);
	settings.beginGroup("highlight");
	settings.setValue("bold", style.bold);
	settings.setValue("italic", style.italic);
	settings.setValue("fontSizePercent", style.fontSizePercent);
	settings.setValue("useTextColor", style.useTextColor);
	settings.setValue("textColor", style.textColor);
	settings.setValue("useBackgroundColor", style.useBackgroundColor);
	settings.setValue("backgroundColor", style.backgroundColor);
	settings.setValue("useOutline", style.useOutline);
	settings.setValue("outlineColor", style.outlineColor);
	settings.setValue("outlinePixels", style.outlinePixels);
	settings.endGroup();
	settings.endGroup();
	settings.sync();
}

bool loadAutoLoadChatEnabled()
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.beginGroup(kSettingsGroup);
	settings.beginGroup("startup");
	const bool enabled = settings.value("autoLoadChat", true).toBool();
	settings.endGroup();
	settings.endGroup();
	return enabled;
}

void saveAutoLoadChatEnabled(bool enabled)
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.beginGroup(kSettingsGroup);
	settings.beginGroup("startup");
	settings.setValue("autoLoadChat", enabled);
	settings.endGroup();
	settings.endGroup();
	settings.sync();
}

bool consumeAutoLoadCrashGuard()
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.beginGroup(kSettingsGroup);
	settings.beginGroup("startup");
	const bool armed = settings.value("autoLoadArmed", false).toBool();
	if (armed)
		settings.setValue("autoLoadArmed", false);
	settings.endGroup();
	settings.endGroup();
	settings.sync();
	return armed;
}

void armAutoLoadCrashGuard()
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.beginGroup(kSettingsGroup);
	settings.beginGroup("startup");
	settings.setValue("autoLoadArmed", true);
	settings.endGroup();
	settings.endGroup();
	settings.sync();
}

void clearAutoLoadCrashGuard()
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.beginGroup(kSettingsGroup);
	settings.beginGroup("startup");
	settings.setValue("autoLoadArmed", false);
	settings.endGroup();
	settings.endGroup();
	settings.sync();
}

QString cssColor(const QString &value, const QString &fallback)
{
	const QColor color(value);
	return color.isValid() ? color.name(QColor::HexRgb) : fallback;
}

QString outlineShadowCss(int pixels, const QString &color)
{
	const QString px = QString::number(pixels);
	const QStringList shadows = {
		"-" + px + "px 0 0 " + color,
		px + "px 0 0 " + color,
		"0 -" + px + "px 0 " + color,
		"0 " + px + "px 0 " + color,
		"-" + px + "px -" + px + "px 0 " + color,
		px + "px -" + px + "px 0 " + color,
		"-" + px + "px " + px + "px 0 " + color,
		px + "px " + px + "px 0 " + color,
	};
	return shadows.join(", ");
}

QString highlightCss(const HighlightStyle &style)
{
	QString lineRules;
	QString textRules;

	if (style.useBackgroundColor) {
		lineRules += QStringLiteral("background-color: %1 !important;\n")
				     .arg(cssColor(style.backgroundColor, "#9147ff"));
		lineRules += QStringLiteral("border-radius: 4px !important;\n");
	}

	if (style.bold)
		textRules += QStringLiteral("font-weight: 800 !important;\n");
	if (style.italic)
		textRules += QStringLiteral("font-style: italic !important;\n");
	if (style.fontSizePercent != 100)
		textRules += QStringLiteral("font-size: ") + QString::number(style.fontSizePercent) +
			     QStringLiteral("% !important;\n");
	if (style.useTextColor)
		textRules += QStringLiteral("color: %1 !important;\n").arg(cssColor(style.textColor, "#ffffff"));
	if (style.useOutline) {
		const QString color = cssColor(style.outlineColor, "#000000");
		textRules += QStringLiteral("text-shadow: %1 !important;\n").arg(outlineShadowCss(style.outlinePixels, color));
	}

	if (lineRules.isEmpty() && textRules.isEmpty())
		textRules = QStringLiteral("font-weight: inherit !important;\n");

	return QStringLiteral(".%1 {\n%2}\n.%1,\n.%1 * {\n%3}\n")
		.arg(QString::fromUtf8(kHighlightClass), lineRules, textRules);
}

QString jsTemplateLiteral(QString value)
{
	value.replace("\\", "\\\\");
	value.replace("`", "\\`");
	value.replace("${", "\\${");
	return value;
}

class HighlightPreview final : public QWidget {
public:
	explicit HighlightPreview(QWidget *parent = nullptr) : QWidget(parent)
	{
		setMinimumHeight(76);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	}

	void setHighlightStyle(const HighlightStyle &newStyle)
	{
		style = newStyle;
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing);

		const QRectF outer = rect().adjusted(0, 0, -1, -1);
		painter.setPen(QColor("#3a3a3d"));
		painter.setBrush(QColor("#0e0e10"));
		painter.drawRoundedRect(outer, 6, 6);

		const QRectF lineRect = outer.adjusted(10, 12, -10, -12);
		if (style.useBackgroundColor) {
			painter.setPen(Qt::NoPen);
			painter.setBrush(QColor(cssColor(style.backgroundColor, "#9147ff")));
			painter.drawRoundedRect(lineRect, 4, 4);
		}

		QFont previewFont = font();
		const qreal baseSize = previewFont.pointSizeF() > 0 ? previewFont.pointSizeF() : 10.0;
		previewFont.setPointSizeF(baseSize * style.fontSizePercent / 100.0);
		previewFont.setBold(style.bold);
		previewFont.setItalic(style.italic);
		painter.setFont(previewFont);

		const QFontMetrics metrics(previewFont);
		const QString sample = metrics.elidedText("bruunooh: Das ist eine hervorgehobene Nachricht", Qt::ElideRight,
						       static_cast<int>(lineRect.width() - 18));
		const QPointF textPos(lineRect.left() + 9,
				      lineRect.center().y() + (metrics.ascent() - metrics.descent()) / 2.0);
		const QColor textColor = style.useTextColor ? QColor(cssColor(style.textColor, "#ffffff")) : QColor("#efeff1");

		QPainterPath textPath;
		textPath.addText(textPos, previewFont, sample);

		if (style.useOutline) {
			QPen outlinePen(QColor(cssColor(style.outlineColor, "#000000")));
			outlinePen.setWidth(style.outlinePixels * 2);
			outlinePen.setJoinStyle(Qt::RoundJoin);
			painter.strokePath(textPath, outlinePen);
		}

		painter.fillPath(textPath, textColor);
	}

private:
	HighlightStyle style;
};

class WebViewChatWidget final : public QWidget {
public:
	explicit WebViewChatWidget(const QString &channel, QWidget *parent = nullptr) : QWidget(parent), channel(channel)
	{
		setAttribute(Qt::WA_NativeWindow);
		setMinimumSize(240, 320);

		loadingLabel = new QLabel("Loading...", this);
		loadingLabel->setAlignment(Qt::AlignCenter);
		loadingLabel->setStyleSheet(
			"QLabel { background: #0e0e10; color: #efeff1; font-size: 14px; font-weight: 600; }");
		loadingLabel->setGeometry(rect());
		loadingLabel->hide();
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
		} else if (webViewStartupAllowed && isVisible()) {
			ensureWebViewStarted();
		}
#endif
	}

	void ensureWebViewStarted()
	{
#ifdef _WIN32
		if (!webViewStartupAllowed || !isVisible())
			return;

		showLoadingPlaceholder();
		QTimer::singleShot(0, this, [this]() { initialize(); });
#endif
	}

	void showLoadingPlaceholder()
	{
		if (initialized)
			return;

		loadingLabel->setGeometry(rect());
		loadingLabel->show();
		loadingLabel->raise();
	}

	void applyHighlightStyle()
	{
#ifdef _WIN32
		if (!webview)
			return;

		const QString css = jsTemplateLiteral(highlightCss(loadHighlightStyle()));
		const QString script = QString::fromUtf8(R"JS(
(() => {
  let style = document.getElementById('%1');
  if (!style) {
    style = document.createElement('style');
    style.id = '%1';
    document.documentElement.appendChild(style);
  }
  style.textContent = `%2`;
})();
)JS")
					       .arg(QString::fromUtf8(kStyleElementId), css);
		const std::wstring wideScript = script.toStdWString();
		webview->ExecuteScript(wideScript.c_str(), nullptr);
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

		const QString css = jsTemplateLiteral(highlightCss(loadHighlightStyle()));
		const QString script = QString::fromUtf8(R"JS(
(() => {
  const HIGHLIGHT_CLASS = '%1';
  let style = document.getElementById('%2');
  if (!style) {
    style = document.createElement('style');
    style.id = '%2';
    document.documentElement.appendChild(style);
  }
  style.textContent = `%3`;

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
					       .arg(QString::fromUtf8(kHighlightClass), QString::fromUtf8(kStyleElementId), css);
		const std::wstring wideScript = script.toStdWString();
		webview->ExecuteScript(wideScript.c_str(), nullptr);
#endif
	}

protected:
	void showEvent(QShowEvent *event) override
	{
		QWidget::showEvent(event);
	}

	void resizeEvent(QResizeEvent *event) override
	{
		QWidget::resizeEvent(event);
		if (loadingLabel)
			loadingLabel->setGeometry(rect());
		updateBounds();
	}

private:
	QString channel;
	bool initializing = false;
	bool initialized = false;
	QLabel *loadingLabel = nullptr;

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
		if (channel.trimmed().isEmpty())
			return L"about:blank";

		const QString url = "https://www.twitch.tv/popout/" + channel + "/chat";
		return url.toStdWString();
	}

	std::wstring startupScript() const
	{
		const QString css = jsTemplateLiteral(highlightCss(loadHighlightStyle()));
		const char *script = R"JS(
(() => {
  const STYLE_ID = '%1';
  const HIGHLIGHT_CLASS = '%2';
  const pending = [];
  const maxPending = 120;

  function installStyle() {
    let style = document.getElementById(STYLE_ID);
    if (!style) {
      style = document.createElement('style');
      style.id = STYLE_ID;
      document.documentElement.appendChild(style);
    }
    style.textContent = `%3`;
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
		return QString::fromUtf8(script)
			.arg(QString::fromUtf8(kStyleElementId), QString::fromUtf8(kHighlightClass), css)
			.toStdWString();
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
								if (loadingLabel)
									loadingLabel->hide();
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
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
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
		settings.sync();
	}

	return channel;
}

void updateColorButton(QPushButton *button, const QColor &color)
{
	const QString background = color.name(QColor::HexRgb);
	const QString foreground = color.lightness() < 128 ? "#ffffff" : "#000000";
	button->setText(background);
	button->setStyleSheet(QStringLiteral("QPushButton { background-color: %1; color: %2; }").arg(background, foreground));
}

bool editHighlightStyle(QWidget *parent, HighlightStyle &style)
{
	QDialog dialog(parent);
	dialog.setWindowTitle("BSTTC Hervorhebung");

	auto *layout = new QFormLayout(&dialog);

	auto *formatRow = new QWidget(&dialog);
	auto *formatLayout = new QHBoxLayout(formatRow);
	formatLayout->setContentsMargins(0, 0, 0, 0);
	auto *boldButton = new QPushButton("B", &dialog);
	boldButton->setCheckable(true);
	boldButton->setChecked(style.bold);
	boldButton->setFixedWidth(36);
	QFont boldFont = boldButton->font();
	boldFont.setBold(true);
	boldButton->setFont(boldFont);
	auto *italicButton = new QPushButton("I", &dialog);
	italicButton->setCheckable(true);
	italicButton->setChecked(style.italic);
	italicButton->setFixedWidth(36);
	QFont italicFont = italicButton->font();
	italicFont.setItalic(true);
	italicButton->setFont(italicFont);
	formatLayout->addWidget(boldButton);
	formatLayout->addWidget(italicButton);
	formatLayout->addStretch();
	layout->addRow("Schrift", formatRow);

	auto *fontSizeRow = new QWidget(&dialog);
	auto *fontSizeLayout = new QHBoxLayout(fontSizeRow);
	fontSizeLayout->setContentsMargins(0, 0, 0, 0);
	auto *fontSizeSlider = new QSlider(Qt::Horizontal, &dialog);
	fontSizeSlider->setRange(80, 180);
	fontSizeSlider->setSingleStep(5);
	fontSizeSlider->setPageStep(10);
	fontSizeSlider->setTickInterval(10);
	fontSizeSlider->setTickPosition(QSlider::TicksBelow);
	fontSizeSlider->setValue(style.fontSizePercent);
	auto *fontSizeValueLabel = new QLabel(&dialog);
	fontSizeValueLabel->setMinimumWidth(54);
	fontSizeLayout->addWidget(fontSizeSlider);
	fontSizeLayout->addWidget(fontSizeValueLabel);
	layout->addRow("Schriftgröße", fontSizeRow);

	auto *textColorCheck = new QCheckBox("Aktiv", &dialog);
	textColorCheck->setChecked(style.useTextColor);
	auto *textColorButton = new QPushButton(&dialog);
	QColor textColor(style.textColor);
	updateColorButton(textColorButton, textColor);
	textColorButton->setEnabled(textColorCheck->isChecked());
	auto *textColorRow = new QWidget(&dialog);
	auto *textColorLayout = new QHBoxLayout(textColorRow);
	textColorLayout->setContentsMargins(0, 0, 0, 0);
	textColorLayout->addWidget(textColorCheck);
	textColorLayout->addWidget(textColorButton);
	layout->addRow("Textfarbe", textColorRow);

	auto *backgroundColorCheck = new QCheckBox("Aktiv", &dialog);
	backgroundColorCheck->setChecked(style.useBackgroundColor);
	auto *backgroundColorButton = new QPushButton(&dialog);
	QColor backgroundColor(style.backgroundColor);
	updateColorButton(backgroundColorButton, backgroundColor);
	backgroundColorButton->setEnabled(backgroundColorCheck->isChecked());
	auto *backgroundColorRow = new QWidget(&dialog);
	auto *backgroundColorLayout = new QHBoxLayout(backgroundColorRow);
	backgroundColorLayout->setContentsMargins(0, 0, 0, 0);
	backgroundColorLayout->addWidget(backgroundColorCheck);
	backgroundColorLayout->addWidget(backgroundColorButton);
	layout->addRow("Hintergrund", backgroundColorRow);

	auto *outlineCheck = new QCheckBox("Aktiv", &dialog);
	outlineCheck->setChecked(style.useOutline);
	auto *outlineColorButton = new QPushButton(&dialog);
	QColor outlineColor(style.outlineColor);
	updateColorButton(outlineColorButton, outlineColor);
	outlineColorButton->setEnabled(outlineCheck->isChecked());
	auto *outlineSizeSpin = new QSpinBox(&dialog);
	outlineSizeSpin->setRange(1, 4);
	outlineSizeSpin->setSuffix(" px");
	outlineSizeSpin->setValue(style.outlinePixels);
	outlineSizeSpin->setEnabled(outlineCheck->isChecked());
	auto *outlineRow = new QWidget(&dialog);
	auto *outlineLayout = new QHBoxLayout(outlineRow);
	outlineLayout->setContentsMargins(0, 0, 0, 0);
	outlineLayout->addWidget(outlineCheck);
	outlineLayout->addWidget(outlineColorButton);
	outlineLayout->addWidget(outlineSizeSpin);
	layout->addRow("Outline", outlineRow);

	auto *preview = new HighlightPreview(&dialog);
	layout->addRow("Vorschau", preview);

	auto collectStyle = [&]() {
		HighlightStyle current;
		current.bold = boldButton->isChecked();
		current.italic = italicButton->isChecked();
		current.fontSizePercent = fontSizeSlider->value();
		current.useTextColor = textColorCheck->isChecked();
		current.textColor = textColor.name(QColor::HexRgb);
		current.useBackgroundColor = backgroundColorCheck->isChecked();
		current.backgroundColor = backgroundColor.name(QColor::HexRgb);
		current.useOutline = outlineCheck->isChecked();
		current.outlineColor = outlineColor.name(QColor::HexRgb);
		current.outlinePixels = outlineSizeSpin->value();
		return current;
	};

	auto refreshPreview = [&]() {
		fontSizeValueLabel->setText(QString::number(fontSizeSlider->value()) + " %");
		preview->setHighlightStyle(collectStyle());
	};

	QObject::connect(textColorCheck, &QCheckBox::toggled, textColorButton, &QWidget::setEnabled);
	QObject::connect(backgroundColorCheck, &QCheckBox::toggled, backgroundColorButton, &QWidget::setEnabled);
	QObject::connect(outlineCheck, &QCheckBox::toggled, outlineColorButton, &QWidget::setEnabled);
	QObject::connect(outlineCheck, &QCheckBox::toggled, outlineSizeSpin, &QWidget::setEnabled);
	QObject::connect(boldButton, &QPushButton::toggled, &dialog, refreshPreview);
	QObject::connect(italicButton, &QPushButton::toggled, &dialog, refreshPreview);
	QObject::connect(fontSizeSlider, &QSlider::valueChanged, &dialog, refreshPreview);
	QObject::connect(textColorCheck, &QCheckBox::toggled, &dialog, refreshPreview);
	QObject::connect(backgroundColorCheck, &QCheckBox::toggled, &dialog, refreshPreview);
	QObject::connect(outlineCheck, &QCheckBox::toggled, &dialog, refreshPreview);
	QObject::connect(outlineSizeSpin, qOverload<int>(&QSpinBox::valueChanged), &dialog, refreshPreview);

	QObject::connect(textColorButton, &QPushButton::clicked, [&]() {
		const QColor picked = QColorDialog::getColor(textColor, &dialog, "BSTTC Textfarbe");
		if (picked.isValid()) {
			textColor = picked;
			updateColorButton(textColorButton, textColor);
			refreshPreview();
		}
	});
	QObject::connect(backgroundColorButton, &QPushButton::clicked, [&]() {
		const QColor picked = QColorDialog::getColor(backgroundColor, &dialog, "BSTTC Hintergrundfarbe");
		if (picked.isValid()) {
			backgroundColor = picked;
			updateColorButton(backgroundColorButton, backgroundColor);
			refreshPreview();
		}
	});
	QObject::connect(outlineColorButton, &QPushButton::clicked, [&]() {
		const QColor picked = QColorDialog::getColor(outlineColor, &dialog, "BSTTC Outline-Farbe");
		if (picked.isValid()) {
			outlineColor = picked;
			updateColorButton(outlineColorButton, outlineColor);
			refreshPreview();
		}
	});
	refreshPreview();

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addRow(buttons);

	if (dialog.exec() != QDialog::Accepted)
		return false;

	style = collectStyle();
	return true;
}

bool registerChatDock(bool prompt, bool reveal)
{
	if (!QApplication::instance()) {
		blog(LOG_WARNING, "[bsttc] Qt application instance not available");
		return false;
	}

	if (dock) {
		if (reveal) {
			dock->show();
			dock->raise();
		}
		return true;
	}

	const QString channel = configuredChannel(prompt);
	if (channel.isEmpty() && prompt)
		return false;

	dock = new WebViewChatWidget(channel);
	dock->setObjectName(kDockId);
	dock->resize(340, 620);
	dock->setWindowTitle("BSTTC");
	QObject::connect(dock, &QObject::destroyed, [](QObject *object) {
		if (object == dock)
			dock = nullptr;
	});

	if (!obs_frontend_add_dock_by_id(kDockId, "BSTTC", dock)) {
		delete dock;
		dock = nullptr;
		blog(LOG_WARNING, "[bsttc] Could not add dock");
		return false;
	}

	if (reveal)
		dock->show();
	return true;
}

void setChannelCallback(void *)
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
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
	settings.sync();

	if (dock) {
		static_cast<WebViewChatWidget *>(dock)->setChannelName(channel);
		dock->show();
		dock->raise();
		return;
	}

	if (registerChatDock(false, true))
		static_cast<WebViewChatWidget *>(dock)->setChannelName(channel);
}

void testHighlightCallback(void *)
{
	if (!dock && !registerChatDock(true, true))
		return;

	static_cast<WebViewChatWidget *>(dock)->ensureWebViewStarted();
	static_cast<WebViewChatWidget *>(dock)->testHighlight();
}

void loadChatCallback(void *)
{
	if (!registerChatDock(true, true))
		return;

	static_cast<WebViewChatWidget *>(dock)->ensureWebViewStarted();
}

void scheduleAutomaticChatLoad()
{
	if (!loadAutoLoadChatEnabled())
		return;

	if (consumeAutoLoadCrashGuard()) {
		blog(LOG_WARNING, "[bsttc] Skipped automatic chat load after previous startup did not complete");
		return;
	}

	if (dock && dock->isVisible())
		static_cast<WebViewChatWidget *>(dock)->showLoadingPlaceholder();

	QTimer::singleShot(kAutoLoadDelayMs, []() {
		registerChatDock(false, false);
		if (!dock || !dock->isVisible())
			return;

		armAutoLoadCrashGuard();
		static_cast<WebViewChatWidget *>(dock)->ensureWebViewStarted();
		QTimer::singleShot(kAutoLoadCrashGuardClearMs, []() { clearAutoLoadCrashGuard(); });
	});
}

void highlightSettingsCallback(void *)
{
	HighlightStyle style = loadHighlightStyle();
	QWidget *parent = dock ? dock : QApplication::activeWindow();
	if (!editHighlightStyle(parent, style))
		return;

	saveHighlightStyle(style);

	if (dock)
		static_cast<WebViewChatWidget *>(dock)->applyHighlightStyle();
}

void showControlDialog(void *)
{
	QDialog dialog(QApplication::activeWindow());
	dialog.setWindowTitle("BSTTC");
	dialog.setMinimumWidth(360);

	auto *layout = new QVBoxLayout(&dialog);

	auto *loadChatButton = new QPushButton("Chat laden", &dialog);
	auto *channelButton = new QPushButton("Kanal festlegen", &dialog);
	auto *highlightButton = new QPushButton("Hervorhebung einstellen", &dialog);
	auto *testButton = new QPushButton("Test-Hervorhebung", &dialog);
	auto *autoLoadCheck = new QCheckBox("Chat nach OBS-Start automatisch laden", &dialog);
	autoLoadCheck->setChecked(loadAutoLoadChatEnabled());

	layout->addWidget(loadChatButton);
	layout->addWidget(channelButton);
	layout->addWidget(highlightButton);
	layout->addWidget(testButton);
	layout->addWidget(autoLoadCheck);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
	layout->addWidget(buttons);

	QObject::connect(loadChatButton, &QPushButton::clicked, []() { loadChatCallback(nullptr); });
	QObject::connect(channelButton, &QPushButton::clicked, []() { setChannelCallback(nullptr); });
	QObject::connect(highlightButton, &QPushButton::clicked, []() { highlightSettingsCallback(nullptr); });
	QObject::connect(testButton, &QPushButton::clicked, []() { testHighlightCallback(nullptr); });
	QObject::connect(autoLoadCheck, &QCheckBox::toggled, [](bool checked) { saveAutoLoadChatEnabled(checked); });
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

	dialog.exec();
}

void frontendEventCallback(enum obs_frontend_event event, void *)
{
	if (event != OBS_FRONTEND_EVENT_FINISHED_LOADING)
		return;

	webViewStartupAllowed = true;
	QTimer::singleShot(1000, []() {
		registerChatDock(false, false);
	});
	scheduleAutomaticChatLoad();
}
} // namespace

bool obs_module_load(void)
{
#ifndef _WIN32
	blog(LOG_WARNING, "[bsttc] WebView2 dock is Windows-only");
	return false;
#else
	obs_frontend_add_tools_menu_item("BSTTC", showControlDialog, nullptr);
	registerChatDock(false, false);
	obs_frontend_add_event_callback(frontendEventCallback, nullptr);
	blog(LOG_INFO, "[bsttc] loaded");
	return true;
#endif
}

void obs_module_unload(void)
{
	webViewStartupAllowed = false;
	obs_frontend_remove_event_callback(frontendEventCallback, nullptr);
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
