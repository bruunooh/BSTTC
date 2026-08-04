#include <obs-module.h>
#include <obs-frontend-api.h>

#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QColorDialog>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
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
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPen>
#include <QPair>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QSettings>
#include <QShowEvent>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStyle>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWidget>
#include <QtGlobal>
#include <util/config-file.h>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include <wrl.h>
#include <WebView2.h>
#endif

#include <functional>
#include <string>
#include <thread>

#ifndef BSTTC_TWITCH_CLIENT_ID
#define BSTTC_TWITCH_CLIENT_ID ""
#endif

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-shared-chat-highlighter", "en-US")

namespace {
constexpr auto *kDockId = "bsttc_twitch_chat";
constexpr auto *kStatsDockId = "bsttc_stream_together_stats";
constexpr auto *kSettingsGroup = "bsttc";
constexpr auto *kHighlightClass = "bsttc-from-this-channel";
constexpr auto *kStyleElementId = "bsttc-shared-chat-style";
constexpr auto *kTwitchDeviceGrantType = "urn:ietf:params:oauth:grant-type:device_code";
constexpr auto *kTwitchOAuthScopes = "chat:read";
constexpr int kAutoLoadDelayMs = 15000;
constexpr int kAutoLoadRetryDelayMs = 5000;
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

struct TwitchApiSettings {
	QString clientId;
	QString accessToken;
	QString refreshToken;
	qint64 accessTokenExpiresAt = 0;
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

QString normalizedAccessToken(QString value)
{
	value = value.trimmed();
	if (value.startsWith("oauth:", Qt::CaseInsensitive))
		value.remove(0, 6);
	if (value.startsWith("Bearer ", Qt::CaseInsensitive))
		value.remove(0, 7);
	return value.trimmed();
}

QString builtInTwitchClientId()
{
	return QString::fromUtf8(BSTTC_TWITCH_CLIENT_ID).trimmed();
}

TwitchApiSettings loadTwitchApiSettings()
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.beginGroup(kSettingsGroup);
	settings.beginGroup("api");
	TwitchApiSettings apiSettings;
	apiSettings.clientId = settings.value("clientId").toString().trimmed();
	if (apiSettings.clientId.isEmpty())
		apiSettings.clientId = builtInTwitchClientId();
	apiSettings.accessToken = normalizedAccessToken(settings.value("accessToken").toString());
	apiSettings.refreshToken = settings.value("refreshToken").toString().trimmed();
	apiSettings.accessTokenExpiresAt = settings.value("accessTokenExpiresAt", 0).toLongLong();
	settings.endGroup();
	settings.endGroup();
	return apiSettings;
}

void saveTwitchApiSettings(const TwitchApiSettings &apiSettings)
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.beginGroup(kSettingsGroup);
	settings.beginGroup("api");
	settings.setValue("clientId", apiSettings.clientId.trimmed());
	settings.setValue("accessToken", normalizedAccessToken(apiSettings.accessToken));
	settings.setValue("refreshToken", apiSettings.refreshToken.trimmed());
	settings.setValue("accessTokenExpiresAt", apiSettings.accessTokenExpiresAt);
	settings.endGroup();
	settings.endGroup();
	settings.sync();
}

struct HttpJsonResult {
	int statusCode = 0;
	QJsonObject json;
	QString body;
	QString error;
};

QString winHttpErrorText(DWORD code)
{
	wchar_t *message = nullptr;
	const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
	const DWORD length = FormatMessageW(flags, nullptr, code, 0, reinterpret_cast<LPWSTR>(&message), 0, nullptr);
	const QString detail = length > 0 && message ? QString::fromWCharArray(message).trimmed() : QString();
	if (message)
		LocalFree(message);
	return detail.isEmpty() ? "WinHTTP Fehler " + QString::number(code)
				: "WinHTTP Fehler " + QString::number(code) + ": " + detail;
}

HttpJsonResult winHttpRequestJson(const QString &method, const QUrl &url, const QByteArray &body,
				  const QList<QPair<QByteArray, QByteArray>> &headers)
{
	HttpJsonResult result;
#ifdef _WIN32
	const bool secure = url.scheme().compare("https", Qt::CaseInsensitive) == 0;
	const INTERNET_PORT port = static_cast<INTERNET_PORT>(url.port(secure ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT));
	const QString host = url.host();

	HINTERNET session = WinHttpOpen(L"BSTTC/0.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
				       WINHTTP_NO_PROXY_BYPASS, 0);
	if (!session) {
		result.error = winHttpErrorText(GetLastError());
		return result;
	}

	HINTERNET connection = WinHttpConnect(session, reinterpret_cast<LPCWSTR>(host.utf16()), port, 0);
	if (!connection) {
		result.error = winHttpErrorText(GetLastError());
		WinHttpCloseHandle(session);
		return result;
	}

	QString objectName = url.path(QUrl::FullyEncoded);
	if (objectName.isEmpty())
		objectName = "/";
	if (url.hasQuery())
		objectName += "?" + url.query(QUrl::FullyEncoded);

	HINTERNET request = WinHttpOpenRequest(connection, reinterpret_cast<LPCWSTR>(method.utf16()),
					     reinterpret_cast<LPCWSTR>(objectName.utf16()), nullptr, WINHTTP_NO_REFERER,
					     WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
	if (!request) {
		result.error = winHttpErrorText(GetLastError());
		WinHttpCloseHandle(connection);
		WinHttpCloseHandle(session);
		return result;
	}

	QString headerText;
	for (const auto &header : headers) {
		headerText += QString::fromLatin1(header.first) + ": " + QString::fromUtf8(header.second) + "\r\n";
	}

	const BOOL sent = WinHttpSendRequest(
		request, headerText.isEmpty() ? WINHTTP_NO_ADDITIONAL_HEADERS : reinterpret_cast<LPCWSTR>(headerText.utf16()),
		headerText.isEmpty() ? 0 : static_cast<DWORD>(-1L),
		body.isEmpty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char *>(body.constData()), static_cast<DWORD>(body.size()),
		static_cast<DWORD>(body.size()), 0);
	if (!sent || !WinHttpReceiveResponse(request, nullptr)) {
		result.error = winHttpErrorText(GetLastError());
		WinHttpCloseHandle(request);
		WinHttpCloseHandle(connection);
		WinHttpCloseHandle(session);
		return result;
	}

	DWORD statusCode = 0;
	DWORD statusSize = sizeof(statusCode);
	WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
			    &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
	result.statusCode = static_cast<int>(statusCode);

	QByteArray responseBody;
	DWORD available = 0;
	do {
		available = 0;
		if (!WinHttpQueryDataAvailable(request, &available)) {
			result.error = winHttpErrorText(GetLastError());
			break;
		}
		if (!available)
			break;

		QByteArray chunk;
		chunk.resize(static_cast<int>(available));
		DWORD read = 0;
		if (!WinHttpReadData(request, chunk.data(), available, &read)) {
			result.error = winHttpErrorText(GetLastError());
			break;
		}
		chunk.resize(static_cast<int>(read));
		responseBody += chunk;
	} while (available > 0);

	result.body = QString::fromUtf8(responseBody);
	const QJsonDocument document = QJsonDocument::fromJson(responseBody);
	if (document.isObject())
		result.json = document.object();

	WinHttpCloseHandle(request);
	WinHttpCloseHandle(connection);
	WinHttpCloseHandle(session);
#else
	result.error = "WinHTTP ist nur unter Windows verfügbar.";
#endif
	return result;
}

void winHttpRequestJsonAsync(QObject *context, const QString &method, const QUrl &url, const QByteArray &body,
			     const QList<QPair<QByteArray, QByteArray>> &headers,
			     const std::function<void(const HttpJsonResult &)> &callback)
{
	QObject *dispatcher = QApplication::instance();
	if (!dispatcher)
		return;

	QPointer<QObject> guard(context);
	std::thread([dispatcher, guard, method, url, body, headers, callback]() {
		const HttpJsonResult result = winHttpRequestJson(method, url, body, headers);
		QMetaObject::invokeMethod(dispatcher, [guard, callback, result]() {
			if (guard)
				callback(result);
		}, Qt::QueuedConnection);
	}).detach();
}

QString httpErrorMessage(const HttpJsonResult &result)
{
	if (!result.error.isEmpty())
		return result.error;
	const QString message = result.json.value("message").toString();
	if (!message.isEmpty())
		return message;
	if (!result.body.trimmed().isEmpty())
		return result.body.trimmed().left(220);
	if (result.statusCode > 0)
		return "HTTP " + QString::number(result.statusCode);
	return "Keine Antwort";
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

	void showLoadingPlaceholder(const QString &message = "Loading...")
	{
		if (initialized)
			return;

		loadingLabel->setText(message);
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
class SharedChatStatsDock;
SharedChatStatsDock *statsDock = nullptr;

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

void configureTwitchApiCallback(void *);

class SharedChatStatsDock final : public QWidget {
public:
	explicit SharedChatStatsDock(QWidget *parent = nullptr) : QWidget(parent)
	{
		setMinimumSize(220, 120);
		setStyleSheet(
			"QWidget { background: #0e0e10; color: #efeff1; }"
			"QLabel#bsttcStatsTotal { font-size: 28px; font-weight: 800; }"
			"QLabel#bsttcStatsTitle { color: #adadb8; font-size: 11px; font-weight: 600; }"
			"QLabel#bsttcStatsStatus { color: #adadb8; font-size: 11px; }"
			"QLabel#bsttcStatsConnection { background: #1f3528; color: #9ff0bd; border-radius: 4px; padding: 5px 8px; }"
			"QLabel#bsttcStatsConnection[connected=\"false\"] { background: #3a2a2a; color: #ffb4a8; }"
			"QPushButton { background: #2f2f35; color: #efeff1; border: 0; border-radius: 4px; padding: 5px 8px; }"
			"QPushButton:hover { background: #3a3a42; }");

		auto *layout = new QVBoxLayout(this);
		layout->setContentsMargins(10, 8, 10, 8);
		layout->setSpacing(6);

		auto *title = new QLabel("Stream Together", this);
		title->setObjectName("bsttcStatsTitle");
		totalLabel = new QLabel("-", this);
		totalLabel->setObjectName("bsttcStatsTotal");
		totalCaptionLabel = new QLabel("Summe Kanal-Viewer", this);
		totalCaptionLabel->setObjectName("bsttcStatsStatus");
		statusLabel = new QLabel("Noch nicht aktualisiert", this);
		statusLabel->setObjectName("bsttcStatsStatus");
		statusLabel->setWordWrap(true);

		rowsWidget = new QWidget(this);
		rowsLayout = new QVBoxLayout(rowsWidget);
		rowsLayout->setContentsMargins(0, 0, 0, 0);
		rowsLayout->setSpacing(3);

		auto *buttonRow = new QWidget(this);
		auto *buttonLayout = new QHBoxLayout(buttonRow);
		buttonLayout->setContentsMargins(0, 0, 0, 0);
		auto *refreshButton = new QPushButton("Aktualisieren", this);
		connectionLabel = new QLabel(this);
		connectionLabel->setObjectName("bsttcStatsConnection");
		connectButton = new QPushButton("Verbinden", this);
		buttonLayout->addWidget(refreshButton);
		buttonLayout->addWidget(connectionLabel);
		buttonLayout->addWidget(connectButton);

		layout->addWidget(title);
		layout->addWidget(totalLabel);
		layout->addWidget(totalCaptionLabel);
		layout->addWidget(rowsWidget);
		layout->addWidget(statusLabel);
		layout->addWidget(buttonRow);

		refreshTimer.setInterval(45000);
		QObject::connect(&refreshTimer, &QTimer::timeout, [this]() { refresh(); });
		QObject::connect(refreshButton, &QPushButton::clicked, [this]() { refresh(); });
		QObject::connect(connectButton, &QPushButton::clicked, [this]() {
			configureTwitchApiCallback(nullptr);
			updateConnectionState();
			refresh();
		});
		updateConnectionState();
		refreshTimer.start();
		QTimer::singleShot(1000, this, [this]() { refresh(); });
	}

	void refresh()
	{
		updateConnectionState();
		const TwitchApiSettings apiSettings = loadTwitchApiSettings();
		if (apiSettings.clientId.isEmpty() || apiSettings.accessToken.isEmpty()) {
			renderEmpty("Twitch nicht verbunden. Im BSTTC-Menü verbinden.");
			return;
		}

		const QString channel = configuredChannel(false);
		if (channel.isEmpty()) {
			renderEmpty("Kein Twitch-Kanal gesetzt.");
			return;
		}

		setStatus("Shared Chat wird geladen...");
		fetchUserId(channel, [this](const QString &broadcasterId) {
			if (broadcasterId.isEmpty()) {
				renderEmpty("Kanal wurde von Twitch nicht gefunden.");
				return;
			}
			fetchSharedChatParticipants(broadcasterId, [this, broadcasterId](QStringList participantIds) {
				const bool sharedChatActive = !participantIds.isEmpty();
				if (!participantIds.contains(broadcasterId))
					participantIds.prepend(broadcasterId);
				participantIds.removeDuplicates();
				fetchUserNames(participantIds, [this, sharedChatActive](const QMap<QString, QString> &names) {
					fetchViewerCounts(names, sharedChatActive);
				});
			});
		});
	}

private:
	QTimer refreshTimer;
	QLabel *totalLabel = nullptr;
	QLabel *totalCaptionLabel = nullptr;
	QLabel *statusLabel = nullptr;
	QLabel *connectionLabel = nullptr;
	QPushButton *connectButton = nullptr;
	QWidget *rowsWidget = nullptr;
	QVBoxLayout *rowsLayout = nullptr;

	void updateConnectionState()
	{
		const TwitchApiSettings apiSettings = loadTwitchApiSettings();
		const bool connected = !apiSettings.clientId.isEmpty() && !apiSettings.accessToken.isEmpty();
		setConnectionState(connected, connected ? "Twitch verbunden" : "Twitch nicht verbunden");
	}

	void setConnectionState(bool connected, const QString &text)
	{
		connectionLabel->setProperty("connected", connected);
		connectionLabel->setText(text);
		connectionLabel->style()->unpolish(connectionLabel);
		connectionLabel->style()->polish(connectionLabel);
		connectButton->setVisible(!connected);
	}

	void setStatus(const QString &status)
	{
		statusLabel->setText(status);
	}

	void clearRows()
	{
		while (QLayoutItem *item = rowsLayout->takeAt(0)) {
			if (QWidget *widget = item->widget())
				widget->deleteLater();
			delete item;
		}
	}

	void renderEmpty(const QString &status)
	{
		totalLabel->setText("-");
		clearRows();
		setStatus(status);
	}

	void renderStats(const QMap<QString, QString> &names, const QMap<QString, int> &viewers, bool sharedChatActive)
	{
		clearRows();
		int total = 0;
		for (auto it = names.constBegin(); it != names.constEnd(); ++it)
			total += viewers.value(it.key(), 0);

		totalLabel->setText(QString::number(total));
		totalCaptionLabel->setText("Summe Kanal-Viewer");

		for (auto it = names.constBegin(); it != names.constEnd(); ++it) {
			const int count = viewers.value(it.key(), 0);
			auto *row = new QLabel(QString("%1  %2").arg(it.value(), QString::number(count)), rowsWidget);
			row->setStyleSheet("QLabel { color: #efeff1; font-size: 12px; }");
			rowsLayout->addWidget(row);
		}

		if (names.isEmpty())
			setStatus("Keine aktive Shared-Chat-Session gefunden.");
		else if (sharedChatActive)
			setStatus("Teilnehmer automatisch aus Shared Chat geladen.");
		else
			setStatus("Keine aktive Shared-Chat-Session; zeige nur den gespeicherten Kanal.");
	}

	QUrl helixUrl(const QString &path, const QUrlQuery &query = QUrlQuery()) const
	{
		QUrl url("https://api.twitch.tv/helix/" + path);
		url.setQuery(query);
		return url;
	}

	bool tokenNeedsRefresh(const TwitchApiSettings &apiSettings) const
	{
		if (apiSettings.accessToken.isEmpty())
			return false;
		if (apiSettings.accessTokenExpiresAt <= 0)
			return false;
		return QDateTime::currentSecsSinceEpoch() >= apiSettings.accessTokenExpiresAt;
	}

	void postForm(const QUrl &url, const QUrlQuery &form, const std::function<void(int, const QJsonObject &)> &callback)
	{
		const QByteArray body = form.toString(QUrl::FullyEncoded).toUtf8();
		QList<QPair<QByteArray, QByteArray>> headers = {
			{"Content-Type", "application/x-www-form-urlencoded"},
		};
		winHttpRequestJsonAsync(this, "POST", url, body, headers, [this, callback](const HttpJsonResult &result) {
			if (!result.error.isEmpty()) {
				renderEmpty("Twitch Netzwerkfehler: " + result.error);
				return;
			}
			callback(result.statusCode, result.json);
		});
	}

	void refreshAccessToken(const TwitchApiSettings &apiSettings, const std::function<void(TwitchApiSettings)> &callback)
	{
		if (apiSettings.clientId.isEmpty() || apiSettings.refreshToken.isEmpty()) {
			setConnectionState(false, "Twitch erneut verbinden");
			renderEmpty("Twitch Verbindung abgelaufen. Bitte erneut verbinden.");
			return;
		}

		QUrlQuery form;
		form.addQueryItem("client_id", apiSettings.clientId);
		form.addQueryItem("grant_type", "refresh_token");
		form.addQueryItem("refresh_token", apiSettings.refreshToken);
		postForm(QUrl("https://id.twitch.tv/oauth2/token"), form, [this, apiSettings, callback](int statusCode, const QJsonObject &json) {
			if (statusCode < 200 || statusCode >= 300) {
				setConnectionState(false, "Twitch erneut verbinden");
				renderEmpty("Twitch Verbindung abgelaufen. Bitte erneut verbinden.");
				return;
			}

			TwitchApiSettings updated = apiSettings;
			updated.accessToken = normalizedAccessToken(json.value("access_token").toString());
			const QString refreshToken = json.value("refresh_token").toString();
			if (!refreshToken.isEmpty())
				updated.refreshToken = refreshToken;
			const int expiresIn = json.value("expires_in").toInt();
			updated.accessTokenExpiresAt = expiresIn > 0 ? QDateTime::currentSecsSinceEpoch() + expiresIn - 60 : 0;
			saveTwitchApiSettings(updated);
			updateConnectionState();
			callback(updated);
		});
	}

	void withAccessToken(const std::function<void(TwitchApiSettings)> &callback)
	{
		const TwitchApiSettings apiSettings = loadTwitchApiSettings();
		if (apiSettings.clientId.isEmpty() || apiSettings.accessToken.isEmpty()) {
			renderEmpty("Twitch nicht verbunden. Im BSTTC-Menü verbinden.");
			return;
		}

		if (tokenNeedsRefresh(apiSettings)) {
			setStatus("Twitch Token wird erneuert...");
			refreshAccessToken(apiSettings, callback);
			return;
		}

		callback(apiSettings);
	}

	void getJson(const QUrl &url, const std::function<void(const QJsonObject &)> &callback)
	{
		withAccessToken([this, url, callback](const TwitchApiSettings &apiSettings) {
			QList<QPair<QByteArray, QByteArray>> headers = {
				{"Client-Id", apiSettings.clientId.toUtf8()},
				{"Authorization", ("Bearer " + apiSettings.accessToken).toUtf8()},
			};
			winHttpRequestJsonAsync(this, "GET", url, {}, headers, [this, callback](const HttpJsonResult &result) {
				if (!result.error.isEmpty()) {
					renderEmpty("Twitch Netzwerkfehler: " + result.error);
					return;
				}
				if (result.statusCode < 200 || result.statusCode >= 300) {
					renderEmpty("Twitch API Fehler: " + httpErrorMessage(result));
					return;
				}
				if (result.json.isEmpty()) {
					renderEmpty("Twitch API Antwort konnte nicht gelesen werden.");
					return;
				}

				callback(result.json);
			});
		});
	}

	void fetchUserId(const QString &login, const std::function<void(const QString &)> &callback)
	{
		QUrlQuery query;
		query.addQueryItem("login", login);
		getJson(helixUrl("users", query), [callback](const QJsonObject &json) {
			const QJsonArray data = json.value("data").toArray();
			if (data.isEmpty()) {
				callback(QString());
				return;
			}
			callback(data.first().toObject().value("id").toString());
		});
	}

	void fetchSharedChatParticipants(const QString &broadcasterId, const std::function<void(QStringList)> &callback)
	{
		QUrlQuery query;
		query.addQueryItem("broadcaster_id", broadcasterId);
		getJson(helixUrl("shared_chat/session", query), [callback](const QJsonObject &json) {
			QStringList ids;
			const QJsonArray sessions = json.value("data").toArray();
			if (!sessions.isEmpty()) {
				const QJsonArray participants = sessions.first().toObject().value("participants").toArray();
				for (const QJsonValue &participantValue : participants) {
					const QJsonObject participant = participantValue.toObject();
					const QString id = participant.value("broadcaster_id").toString();
					if (!id.isEmpty())
						ids.append(id);
				}
			}
			callback(ids);
		});
	}

	void fetchUserNames(const QStringList &ids, const std::function<void(QMap<QString, QString>)> &callback)
	{
		if (ids.isEmpty()) {
			callback({});
			return;
		}

		QUrlQuery query;
		for (const QString &id : ids)
			query.addQueryItem("id", id);

		getJson(helixUrl("users", query), [callback](const QJsonObject &json) {
			QMap<QString, QString> names;
			for (const QJsonValue &userValue : json.value("data").toArray()) {
				const QJsonObject user = userValue.toObject();
				const QString id = user.value("id").toString();
				const QString name = user.value("display_name").toString(user.value("login").toString());
				if (!id.isEmpty())
					names.insert(id, name);
			}
			callback(names);
		});
	}

	void fetchViewerCounts(const QMap<QString, QString> &names, bool sharedChatActive)
	{
		if (names.isEmpty()) {
			renderStats(names, {}, sharedChatActive);
			return;
		}

		QUrlQuery query;
		for (auto it = names.constBegin(); it != names.constEnd(); ++it)
			query.addQueryItem("user_id", it.key());

		getJson(helixUrl("streams", query), [this, names, sharedChatActive](const QJsonObject &json) {
			QMap<QString, int> viewers;
			for (const QJsonValue &streamValue : json.value("data").toArray()) {
				const QJsonObject stream = streamValue.toObject();
				const QString id = stream.value("user_id").toString();
				if (!id.isEmpty())
					viewers.insert(id, stream.value("viewer_count").toInt());
			}
			renderStats(names, viewers, sharedChatActive);
		});
	}
};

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

bool registerStatsDock(bool reveal)
{
	if (!QApplication::instance()) {
		blog(LOG_WARNING, "[bsttc] Qt application instance not available");
		return false;
	}

	if (statsDock) {
		if (reveal) {
			statsDock->show();
			statsDock->raise();
		}
		return true;
	}

	statsDock = new SharedChatStatsDock();
	statsDock->setObjectName(kStatsDockId);
	statsDock->resize(260, 180);
	statsDock->setWindowTitle("BSTTC Stats");
	QObject::connect(statsDock, &QObject::destroyed, [](QObject *object) {
		if (object == statsDock)
			statsDock = nullptr;
	});

	if (!obs_frontend_add_dock_by_id(kStatsDockId, "BSTTC Stats", statsDock)) {
		delete statsDock;
		statsDock = nullptr;
		blog(LOG_WARNING, "[bsttc] Could not add stats dock");
		return false;
	}

	if (reveal)
		statsDock->show();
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
	} else if (registerChatDock(false, true)) {
		static_cast<WebViewChatWidget *>(dock)->setChannelName(channel);
	}

	if (statsDock)
		statsDock->refresh();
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

void showStatsDockCallback(void *)
{
	if (registerStatsDock(true) && statsDock)
		statsDock->refresh();
}

void configureTwitchApiCallback(void *)
{
	TwitchApiSettings apiSettings = loadTwitchApiSettings();

	QDialog dialog(QApplication::activeWindow());
	dialog.setWindowTitle("BSTTC Twitch verbinden");
	dialog.setMinimumWidth(440);

	auto *layout = new QVBoxLayout(&dialog);
	auto *statusLabel = new QLabel(&dialog);
	statusLabel->setWordWrap(true);
	auto *codeLabel = new QLabel("Code: -", &dialog);
	QFont codeFont = codeLabel->font();
	codeFont.setPointSize(codeFont.pointSize() + 7);
	codeFont.setBold(true);
	codeLabel->setFont(codeFont);
	codeLabel->setAlignment(Qt::AlignCenter);

	auto *connectButton = new QPushButton("Mit Twitch verbinden", &dialog);
	auto *openButton = new QPushButton("Twitch-Seite öffnen", &dialog);
	auto *copyButton = new QPushButton("Code kopieren", &dialog);
	openButton->setEnabled(false);
	copyButton->setEnabled(false);

	auto *developerRow = new QWidget(&dialog);
	auto *developerLayout = new QFormLayout(developerRow);
	developerLayout->setContentsMargins(0, 6, 0, 0);
	auto *clientIdInput = new QLineEdit(apiSettings.clientId, &dialog);
	clientIdInput->setPlaceholderText("nur nötig, wenn der Build keine Client-ID enthält");
	developerLayout->addRow("Entwickler Client-ID", clientIdInput);
	developerRow->setVisible(builtInTwitchClientId().isEmpty());

	auto *buttonRow = new QWidget(&dialog);
	auto *buttonLayout = new QHBoxLayout(buttonRow);
	buttonLayout->setContentsMargins(0, 0, 0, 0);
	buttonLayout->addWidget(connectButton);
	buttonLayout->addWidget(openButton);
	buttonLayout->addWidget(copyButton);

	layout->addWidget(statusLabel);
	layout->addWidget(codeLabel);
	layout->addWidget(buttonRow);
	layout->addWidget(developerRow);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
	layout->addWidget(buttons);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

	QTimer pollTimer(&dialog);
	QString deviceCode;
	QString userCode;
	QString verificationUri;
	QString activeClientId;
	int pollIntervalMs = 5000;
	qint64 expiresAt = 0;

	auto effectiveClientId = [&]() {
		const QString builtIn = builtInTwitchClientId();
		return builtIn.isEmpty() ? clientIdInput->text().trimmed() : builtIn;
	};

	auto postOAuthForm = [&](const QUrl &url, const QUrlQuery &form, const std::function<void(const HttpJsonResult &)> &callback) {
		const QByteArray body = form.toString(QUrl::FullyEncoded).toUtf8();
		QList<QPair<QByteArray, QByteArray>> headers = {
			{"Content-Type", "application/x-www-form-urlencoded"},
		};
		winHttpRequestJsonAsync(&dialog, "POST", url, body, headers, callback);
	};

	std::function<void()> pollForToken;
	pollForToken = [&]() {
		if (deviceCode.isEmpty())
			return;
		if (QDateTime::currentSecsSinceEpoch() >= expiresAt) {
			pollTimer.stop();
			statusLabel->setText("Der Twitch-Code ist abgelaufen. Bitte erneut verbinden.");
			connectButton->setEnabled(true);
			return;
		}

		QUrlQuery form;
		form.addQueryItem("client_id", activeClientId);
		form.addQueryItem("scopes", kTwitchOAuthScopes);
		form.addQueryItem("device_code", deviceCode);
		form.addQueryItem("grant_type", kTwitchDeviceGrantType);
		postOAuthForm(QUrl("https://id.twitch.tv/oauth2/token"), form,
			      [&](const HttpJsonResult &result) {
				      if (result.statusCode == 400 && result.json.value("message").toString() == "authorization_pending")
					      return;
				      if (!result.error.isEmpty() || result.statusCode < 200 || result.statusCode >= 300) {
					      pollTimer.stop();
					      statusLabel->setText("Twitch-Verbindung konnte nicht abgeschlossen werden: " + httpErrorMessage(result));
					      connectButton->setEnabled(true);
					      return;
				      }

				      TwitchApiSettings updated;
				      updated.clientId = activeClientId;
				      updated.accessToken = normalizedAccessToken(result.json.value("access_token").toString());
				      updated.refreshToken = result.json.value("refresh_token").toString();
				      const int expiresIn = result.json.value("expires_in").toInt();
				      updated.accessTokenExpiresAt = expiresIn > 0 ? QDateTime::currentSecsSinceEpoch() + expiresIn - 60 : 0;
				      saveTwitchApiSettings(updated);
				      pollTimer.stop();
				      statusLabel->setText("Twitch ist verbunden.");
				      if (statsDock)
					      statsDock->refresh();
				      QTimer::singleShot(800, &dialog, &QDialog::accept);
			      });
	};

	QObject::connect(&pollTimer, &QTimer::timeout, &dialog, [&]() { pollForToken(); });

	QObject::connect(connectButton, &QPushButton::clicked, &dialog, [&]() {
		activeClientId = effectiveClientId();
		if (activeClientId.isEmpty()) {
			statusLabel->setText("Dieser Build enthält noch keine Twitch Client-ID.");
			return;
		}

		connectButton->setEnabled(false);
		openButton->setEnabled(false);
		copyButton->setEnabled(false);
		statusLabel->setText("Twitch-Verbindung wird gestartet...");

		QUrlQuery form;
		form.addQueryItem("client_id", activeClientId);
		form.addQueryItem("scopes", kTwitchOAuthScopes);
		postOAuthForm(QUrl("https://id.twitch.tv/oauth2/device"), form,
			      [&](const HttpJsonResult &result) {
				      if (!result.error.isEmpty() || result.statusCode < 200 || result.statusCode >= 300) {
					      statusLabel->setText("Twitch-Verbindung konnte nicht gestartet werden: " + httpErrorMessage(result));
					      connectButton->setEnabled(true);
					      return;
				      }

				      deviceCode = result.json.value("device_code").toString();
				      userCode = result.json.value("user_code").toString();
				      verificationUri = result.json.value("verification_uri").toString();
				      const int expiresIn = result.json.value("expires_in").toInt(1800);
				      pollIntervalMs = qMax(1000, result.json.value("interval").toInt(5) * 1000);
				      expiresAt = QDateTime::currentSecsSinceEpoch() + expiresIn;

				      codeLabel->setText("Code: " + userCode);
				      statusLabel->setText("Bestätige den Code auf der Twitch-Seite. BSTTC wartet automatisch.");
				      openButton->setEnabled(!verificationUri.isEmpty());
				      copyButton->setEnabled(!userCode.isEmpty());
				      if (!verificationUri.isEmpty())
					      QDesktopServices::openUrl(QUrl(verificationUri));
				      pollTimer.start(pollIntervalMs);
				      pollForToken();
			      });
	});

	QObject::connect(openButton, &QPushButton::clicked, &dialog, [&]() {
		if (!verificationUri.isEmpty())
			QDesktopServices::openUrl(QUrl(verificationUri));
	});
	QObject::connect(copyButton, &QPushButton::clicked, &dialog, [&]() {
		if (!userCode.isEmpty())
			QApplication::clipboard()->setText(userCode);
	});

	const bool connected = !apiSettings.accessToken.isEmpty();
	statusLabel->setText(connected ? "Twitch ist verbunden. Du kannst die Verbindung bei Bedarf erneuern."
				       : "Ein Klick startet die Twitch-Verbindung.");
	dialog.exec();
}

bool obsIsWaitingForInput()
{
	if (QApplication::activeModalWidget() || QApplication::activePopupWidget())
		return true;

	for (QWidget *widget : QApplication::topLevelWidgets()) {
		if (widget && widget->isVisible() && widget->isModal())
			return true;
	}

	return false;
}

void tryAutomaticChatLoad()
{
	registerChatDock(false, false);
	if (!dock || !dock->isVisible())
		return;

	auto *chatDock = static_cast<WebViewChatWidget *>(dock);
	if (obsIsWaitingForInput()) {
		chatDock->showLoadingPlaceholder("Warte auf OBS...");
		QTimer::singleShot(kAutoLoadRetryDelayMs, []() { tryAutomaticChatLoad(); });
		return;
	}

	armAutoLoadCrashGuard();
	chatDock->ensureWebViewStarted();
	QTimer::singleShot(kAutoLoadCrashGuardClearMs, []() { clearAutoLoadCrashGuard(); });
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
		static_cast<WebViewChatWidget *>(dock)->showLoadingPlaceholder("Loading...");

	QTimer::singleShot(kAutoLoadDelayMs, []() { tryAutomaticChatLoad(); });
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
	auto *statsButton = new QPushButton("Stats-Dock anzeigen", &dialog);
	auto *apiButton = new QPushButton("Twitch verbinden", &dialog);
	auto *autoLoadCheck = new QCheckBox("Chat nach OBS-Start automatisch laden", &dialog);
	autoLoadCheck->setChecked(loadAutoLoadChatEnabled());

	layout->addWidget(loadChatButton);
	layout->addWidget(channelButton);
	layout->addWidget(highlightButton);
	layout->addWidget(testButton);
	layout->addWidget(statsButton);
	layout->addWidget(apiButton);
	layout->addWidget(autoLoadCheck);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
	layout->addWidget(buttons);

	QObject::connect(loadChatButton, &QPushButton::clicked, []() { loadChatCallback(nullptr); });
	QObject::connect(channelButton, &QPushButton::clicked, []() { setChannelCallback(nullptr); });
	QObject::connect(highlightButton, &QPushButton::clicked, []() { highlightSettingsCallback(nullptr); });
	QObject::connect(testButton, &QPushButton::clicked, []() { testHighlightCallback(nullptr); });
	QObject::connect(statsButton, &QPushButton::clicked, []() { showStatsDockCallback(nullptr); });
	QObject::connect(apiButton, &QPushButton::clicked, []() { configureTwitchApiCallback(nullptr); });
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
		registerStatsDock(false);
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
	registerStatsDock(false);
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
	if (statsDock)
		obs_frontend_remove_dock(kStatsDockId);
	dock = nullptr;
	statsDock = nullptr;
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
