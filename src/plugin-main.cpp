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
#include <QDockWidget>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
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
#include <QMessageBox>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPen>
#include <QPair>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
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
#include <dpapi.h>
#endif

#include "obs-browser/browser-panel.hpp"

#include <functional>
#include <mutex>
#include <string>
#include <thread>

#ifndef BSTTC_TWITCH_CLIENT_ID
#define BSTTC_TWITCH_CLIENT_ID ""
#endif

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("bsttc", "en-US")

namespace {
constexpr auto *kDockId = "bsttc_twitch_chat";
constexpr auto *kStatsDockId = "bsttc_stream_together_stats";
constexpr auto *kSettingsGroup = "bsttc";
constexpr auto *kOwnAttribute = "data-bsttc-own";
constexpr auto *kTestAttribute = "data-bsttc-test";
constexpr auto *kStyleElementId = "bsttc-shared-chat-style";
constexpr auto *kTwitchDeviceGrantType = "urn:ietf:params:oauth:grant-type:device_code";
constexpr auto *kTwitchOAuthScopes = "chat:read";
constexpr int kAutoLoadRetryDelayMs = 5000;
constexpr int kBrowserStartRetryDelayMs = 500;
constexpr int kAutoLoadCrashGuardClearMs = 60000;
constexpr int kTestScriptResetMs = 15000;
constexpr int kHttpTimeoutMs = 10000;
constexpr int kMaxHttpResponseBytes = 1024 * 1024;
bool startupFinished = false;
QCef *browserPanels = nullptr;

QString configuredChannel(bool prompt);
bool obsIsWaitingForInput();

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

// Third-party emotes in the chat. The values are the emote flags of BetterTTV, which loads all three.
enum EmoteProvider { kEmotesBttv = 1, kEmotesFfz = 4, kEmotes7tv = 16 };
constexpr int kAllEmoteProviders = kEmotesBttv | kEmotesFfz | kEmotes7tv;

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

int loadEmoteProviders()
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	return settings.value(QString::fromUtf8(kSettingsGroup) + "/emotes/providers", 0).toInt() & kAllEmoteProviders;
}

void saveEmoteProviders(int providers)
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.setValue(QString::fromUtf8(kSettingsGroup) + "/emotes/providers", providers & kAllEmoteProviders);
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

void setAutoLoadCrashGuard(bool armed)
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.beginGroup(kSettingsGroup);
	settings.beginGroup("startup");
	settings.setValue("autoLoadArmed", armed);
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

// Encrypts for the current Windows user. Returns an empty string on failure.
QString protectSecret(const QString &secret)
{
	QByteArray plain = secret.toUtf8();
	DATA_BLOB input = {static_cast<DWORD>(plain.size()), reinterpret_cast<BYTE *>(plain.data())};
	DATA_BLOB output = {};
	if (plain.isEmpty() ||
	    !CryptProtectData(&input, L"BSTTC", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
		return {};
	const QByteArray encrypted(reinterpret_cast<char *>(output.pbData), static_cast<int>(output.cbData));
	LocalFree(output.pbData);
	return QString::fromLatin1(encrypted.toBase64());
}

QString unprotectSecret(const QString &secret)
{
	QByteArray encrypted = QByteArray::fromBase64(secret.toLatin1());
	DATA_BLOB input = {static_cast<DWORD>(encrypted.size()), reinterpret_cast<BYTE *>(encrypted.data())};
	DATA_BLOB output = {};
	if (encrypted.isEmpty() ||
	    !CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
		return {};
	const QString plain = QString::fromUtf8(reinterpret_cast<char *>(output.pbData), static_cast<int>(output.cbData));
	SecureZeroMemory(output.pbData, output.cbData);
	LocalFree(output.pbData);
	return plain;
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
	apiSettings.accessToken = unprotectSecret(settings.value("accessTokenProtected").toString());
	apiSettings.refreshToken = unprotectSecret(settings.value("refreshTokenProtected").toString());
	apiSettings.accessTokenExpiresAt = settings.value("accessTokenExpiresAt", 0).toLongLong();
	settings.endGroup();
	settings.endGroup();
	return apiSettings;
}

void saveTwitchApiSettings(const TwitchApiSettings &apiSettings)
{
	const QString accessToken = protectSecret(normalizedAccessToken(apiSettings.accessToken));
	const QString refreshToken = protectSecret(apiSettings.refreshToken.trimmed());
	if (accessToken.isEmpty() && !apiSettings.accessToken.isEmpty())
		blog(LOG_WARNING, "[bsttc] Could not encrypt the Twitch login, it is not saved");

	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	settings.beginGroup(kSettingsGroup);
	settings.beginGroup("api");
	settings.setValue("clientId", apiSettings.clientId.trimmed());
	settings.setValue("accessTokenProtected", accessToken);
	settings.setValue("refreshTokenProtected", refreshToken);
	settings.setValue("accessTokenExpiresAt", apiSettings.accessTokenExpiresAt);
	settings.remove("accessToken");
	settings.remove("refreshToken");
	settings.endGroup();
	settings.endGroup();
	settings.sync();
}

// Versions up to 0.1.0 stored the tokens as plain text.
void migratePlainTextTokens()
{
	QSettings settings(settingsFilePath(), QSettings::IniFormat);
	const QString prefix = QString::fromUtf8(kSettingsGroup) + "/api/";
	if (!settings.contains(prefix + "accessToken") && !settings.contains(prefix + "refreshToken"))
		return;

	TwitchApiSettings apiSettings = loadTwitchApiSettings();
	if (apiSettings.accessToken.isEmpty()) {
		apiSettings.accessToken = settings.value(prefix + "accessToken").toString();
		apiSettings.refreshToken = settings.value(prefix + "refreshToken").toString();
	}
	saveTwitchApiSettings(apiSettings);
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
	if (url.scheme() != "https") {
		result.error = "Nur HTTPS ist erlaubt.";
		return result;
	}
	const INTERNET_PORT port = static_cast<INTERNET_PORT>(url.port(INTERNET_DEFAULT_HTTPS_PORT));
	const QString host = url.host();

	HINTERNET session = WinHttpOpen(L"BSTTC/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
				       WINHTTP_NO_PROXY_BYPASS, 0);
	if (!session) {
		result.error = winHttpErrorText(GetLastError());
		return result;
	}

	DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
	if (!WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
		// Windows 10 does not know TLS 1.3 here.
		protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
		WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
	}
	WinHttpSetTimeouts(session, kHttpTimeoutMs, kHttpTimeoutMs, kHttpTimeoutMs, kHttpTimeoutMs);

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
					     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
	if (!request) {
		result.error = winHttpErrorText(GetLastError());
		WinHttpCloseHandle(connection);
		WinHttpCloseHandle(session);
		return result;
	}

	// A redirect would send the token to another address.
	DWORD disabled = WINHTTP_DISABLE_REDIRECTS;
	if (!WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled))) {
		result.error = winHttpErrorText(GetLastError());
		WinHttpCloseHandle(request);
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
		if (responseBody.size() > kMaxHttpResponseBytes) {
			result.error = "Die Antwort ist zu groß.";
			break;
		}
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

// Requests can outlive the Qt application. Results are only delivered until OBS exits.
std::mutex httpDeliveryMutex;
bool httpDeliveryStopped = false;

void stopHttpDelivery()
{
	std::lock_guard<std::mutex> lock(httpDeliveryMutex);
	httpDeliveryStopped = true;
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
		std::lock_guard<std::mutex> lock(httpDeliveryMutex);
		if (httpDeliveryStopped)
			return;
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

	// Only on the line itself: on nested elements a percentage would multiply with every level.
	if (style.fontSizePercent != 100)
		lineRules += QStringLiteral("font-size: ") + QString::number(style.fontSizePercent) +
			     QStringLiteral("% !important;\nline-height: 1.5 !important;\n");

	if (style.bold)
		textRules += QStringLiteral("font-weight: 800 !important;\n");
	if (style.italic)
		textRules += QStringLiteral("font-style: italic !important;\n");
	if (style.useTextColor)
		textRules += QStringLiteral("color: %1 !important;\n").arg(cssColor(style.textColor, "#ffffff"));
	if (style.useOutline) {
		const QString color = cssColor(style.outlineColor, "#000000");
		textRules += QStringLiteral("text-shadow: %1 !important;\n").arg(outlineShadowCss(style.outlinePixels, color));
	}

	return QStringLiteral(":is([%1], [%2]) {\n%3}\n:is([%1], [%2]),\n:is([%1], [%2]) * {\n%4}\n")
		.arg(QString::fromUtf8(kOwnAttribute), QString::fromUtf8(kTestAttribute), lineRules, textRules);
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

QString highlightScript()
{
	const QString css = jsTemplateLiteral(highlightCss(loadHighlightStyle()));
	const char *script = R"JS(
(() => {
  if (!/(^|\.)twitch\.tv$/.test(location.hostname)) return;

  const STYLE_ID = '%1';
  const OWN_ATTRIBUTE = '%2';
  const LINE_SELECTOR = '[data-a-target="chat-line-message"]';

  let style = document.getElementById(STYLE_ID);
  if (!style) {
    style = document.createElement('style');
    style.id = STYLE_ID;
    document.documentElement.appendChild(style);
  }
  style.textContent = `%3`;

  // Running the script again only updates the style.
  if (window.__bsttcObserver) return;

  // Twitch keeps the message behind a chat line in its React props.
  function messageProps(line) {
    const key = Object.keys(line).find((name) => name.startsWith('__reactFiber$'));
    let fiber = key ? line[key] : null;
    for (let depth = 0; fiber && depth < 12; ++depth, fiber = fiber.return) {
      const props = fiber.memoizedProps;
      if (props && props.channelID && props.message && typeof props.message === 'object') return props;
    }
    return null;
  }

  function sessionActive(props) {
    if (props.isSharedChatMessage) return true;
    const channels = props.sharedChatDataByChannelID;
    if (!channels) return false;
    return (channels.size ?? Object.keys(channels).length) > 0;
  }

  let warned = false;
  function mark(line) {
    const props = messageProps(line);
    if (!props) {
      if (!warned) console.warn('[bsttc] Twitch chat line without message data, highlighting is not possible');
      warned = true;
      return;
    }
    // Outside a session nothing is highlighted. Within one, a message without a source was sent from here.
    const source = props.message.sourceRoomID;
    const own = sessionActive(props) && (!source || String(source) === String(props.channelID));
    line.toggleAttribute(OWN_ATTRIBUTE, own);
  }

  function scan(node) {
    if (node.nodeType !== Node.ELEMENT_NODE) return;
    if (node.matches(LINE_SELECTOR)) mark(node);
    else node.querySelectorAll(LINE_SELECTOR).forEach(mark);
  }

  window.__bsttcObserver = new MutationObserver((mutations) => {
    for (const mutation of mutations) mutation.addedNodes.forEach(scan);
  });
  window.__bsttcObserver.observe(document.documentElement, { childList: true, subtree: true });
  scan(document.documentElement);
})();
)JS";
	return QString::fromUtf8(script).arg(QString::fromUtf8(kStyleElementId), QString::fromUtf8(kOwnAttribute), css);
}

// Runs BetterTTV in the chat page, the same way OBS does in its own Twitch dock.
QString emoteScript()
{
	const int providers = loadEmoteProviders();
	if (!providers)
		return {};

	const char *script = R"JS(
(() => {
  // Only in the chat itself, never on pages such as the Twitch login.
  if (location.origin !== 'https://www.twitch.tv' || !/^\/popout\/[^/]+\/chat\/?$/.test(location.pathname)) return;
  if (window.__betterttv) return;

  const ALL_PROVIDERS = %1;
  const DEFAULT_FLAGS = 2 | 32; // animated emotes, emote modifiers
  let settings = {};
  try {
    settings = JSON.parse(localStorage.getItem('bttv_settings')) || {};
  } catch (error) {
    console.warn('[bsttc] Replacing unreadable BetterTTV settings');
  }
  const [flags, changed] = Array.isArray(settings.emotes) ? settings.emotes : [DEFAULT_FLAGS, 0];
  settings.emotes = [(flags & ~ALL_PROVIDERS) | %2, changed | ALL_PROVIDERS];
  localStorage.setItem('bttv_settings', JSON.stringify(settings));

  const script = document.createElement('script');
  script.src = 'https://cdn.betterttv.net/betterttv.js';
  script.onerror = () => console.warn('[bsttc] BetterTTV could not be loaded');
  document.head.appendChild(script);
})();
)JS";
	return QString::fromUtf8(script).arg(QString::number(kAllEmoteProviders), QString::number(providers));
}

QString pageScript()
{
	return highlightScript() + emoteScript();
}

QString highlightTestScript()
{
	const char *script = R"JS(
(() => {
  const deadline = Date.now() + 10000;
  const run = () => {
    const line = Array.from(document.querySelectorAll('[data-a-target="chat-line-message"]')).at(-1);
    if (line) {
      line.setAttribute('%1', '');
      line.scrollIntoView({ block: 'nearest' });
      setTimeout(() => line.removeAttribute('%1'), 8000);
      return;
    }
    if (Date.now() < deadline) {
      setTimeout(run, 300);
      return;
    }
    const notice = document.createElement('div');
    notice.style.cssText = 'position:fixed;left:12px;right:12px;bottom:12px;z-index:999999;padding:10px 12px;border-radius:6px;background:#9147ff;color:#fff;font:600 13px Arial,sans-serif;text-align:center;';
    notice.textContent = 'BSTTC Test: Schreibe zuerst eine Chatnachricht, dann erneut testen.';
    document.body.appendChild(notice);
    setTimeout(() => notice.remove(), 4500);
  };
  run();
})();
)JS";
	return QString::fromUtf8(script).arg(QString::fromUtf8(kTestAttribute));
}

QString configString(config_t *config, const char *section, const char *name)
{
	if (!config)
		return {};

	const char *value = config_get_string(config, section, name);
	return value ? QString::fromUtf8(value) : QString();
}

// OBS keeps the Twitch login of its own chat dock in one cookie store per profile. Using the same store
// signs the user in here as well. The path must match InitPanelCookieManager() in OBS.
QCefCookieManager *createObsCookieManager()
{
	const QString cookieId = configString(obs_frontend_get_profile_config(), "Panels", "CookieId");
	if (cookieId.isEmpty())
		return nullptr;
	return browserPanels->create_cookie_manager("obs_profile_cookies/" + cookieId.toStdString());
}

// Hosts Twitch's popout chat in the browser that ships with OBS (obs-browser).
class ChatDockWidget final : public QWidget {
public:
	explicit ChatDockWidget(const QString &channel, QWidget *parent = nullptr) : QWidget(parent), channel(channel)
	{
		setMinimumSize(240, 320);

		layout = new QVBoxLayout(this);
		layout->setContentsMargins(0, 0, 0, 0);

		placeholder = new QWidget(this);
		placeholder->setStyleSheet("QWidget { background: #0e0e10; color: #efeff1; }"
					   "QPushButton { background: #9147ff; border: 0; border-radius: 4px; padding: 7px 14px; }");
		auto *placeholderLayout = new QVBoxLayout(placeholder);
		placeholderLabel = new QLabel("Der Chat ist noch nicht geladen.", placeholder);
		placeholderLabel->setAlignment(Qt::AlignCenter);
		placeholderLabel->setWordWrap(true);
		auto *loadButton = new QPushButton("Chat laden", placeholder);
		QObject::connect(loadButton, &QPushButton::clicked, this, [this]() { loadChat(); });
		placeholderLayout->addStretch();
		placeholderLayout->addWidget(placeholderLabel);
		placeholderLayout->addWidget(loadButton, 0, Qt::AlignCenter);
		placeholderLayout->addStretch();
		layout->addWidget(placeholder);
	}

	void setChannelName(const QString &channelName)
	{
		channel = channelName;
		if (browser)
			browser->setURL(chatUrl());
	}

	// Loads the chat, or loads it again if the dock shows another page by now.
	bool loadChat(const QString &extraScript = QString())
	{
		if (!startupFinished || releasingBrowser)
			return false;

		if (channel.isEmpty())
			channel = configuredChannel(false);
		if (channel.isEmpty()) {
			placeholderLabel->setText("Kein Twitch-Kanal gesetzt.\nWerkzeuge > BSTTC > Kanal festlegen");
			return false;
		}

		if (browser) {
			browser->setURL(chatUrl());
			return true;
		}

		if (!browserPanels)
			browserPanels = obs_browser_init_panel();
		if (browserPanels && !browserPanels->init_browser()) {
			// The cookie store is only available once the OBS browser is running.
			placeholderLabel->setText("Der OBS-Browser startet...");
			if (!browserStartPending) {
				browserStartPending = true;
				QTimer::singleShot(kBrowserStartRetryDelayMs, this, [this, extraScript]() {
					browserStartPending = false;
					loadChat(extraScript);
				});
			}
			return true;
		}

		if (browserPanels && !cookies)
			cookies = createObsCookieManager();
		browser = browserPanels ? browserPanels->create_widget(this, chatUrl(), cookies) : nullptr;
		if (!browser) {
			placeholderLabel->setText("Der OBS-Browser ist nicht verfügbar.\nBitte das Plugin obs-browser aktivieren.");
			blog(LOG_WARNING, "[bsttc] obs-browser is not available, chat cannot be shown");
			return false;
		}

		// Must be set before the widget is shown, because that creates the browser. Popups stay forbidden:
		// OBS then opens links from the chat in the default browser, where the address is visible.
		browser->setStartupScript((pageScript() + extraScript).toStdString());
		placeholder->hide();
		layout->addWidget(browser);
		browser->show();
		return true;
	}

	// Called once OBS has started and whenever the dock becomes visible.
	void autoLoadChat()
	{
		if (!startupFinished || browser || autoLoadBlocked || !isVisible() || !loadAutoLoadChatEnabled())
			return;

		if (obsIsWaitingForInput()) {
			placeholderLabel->setText("Warte auf OBS...");
			if (!autoLoadPending) {
				autoLoadPending = true;
				QTimer::singleShot(kAutoLoadRetryDelayMs, this, [this]() {
					autoLoadPending = false;
					autoLoadChat();
				});
			}
			return;
		}

		setAutoLoadCrashGuard(true);
		if (!loadChat()) {
			setAutoLoadCrashGuard(false);
			return;
		}
		QTimer::singleShot(kAutoLoadCrashGuardClearMs, this, []() { setAutoLoadCrashGuard(false); });
	}

	void blockAutoLoad()
	{
		autoLoadBlocked = true;
		placeholderLabel->setText("OBS wurde beim letzten Mal nicht sauber beendet.\n"
					  "Der Chat wird deshalb einmal nicht automatisch geladen.");
	}

	void applyHighlightStyle()
	{
		if (!browser)
			return;
		browser->setStartupScript(pageScript().toStdString());
		browser->executeJavaScript(highlightScript().toStdString());
	}

	// Loaded emote scripts cannot be removed from a page, so the chat is loaded again.
	void applyEmoteProviders()
	{
		if (!browser)
			return;
		browser->setStartupScript(pageScript().toStdString());
		browser->setURL(chatUrl());
	}

	void testHighlight()
	{
		if (browser) {
			browser->executeJavaScript(highlightTestScript().toStdString());
			return;
		}

		// A new browser cannot run scripts yet, so the test runs once the page has loaded.
		if (loadChat(highlightTestScript()))
			QTimer::singleShot(kTestScriptResetMs, this, [this]() {
				if (browser)
					browser->setStartupScript(pageScript().toStdString());
			});
	}

	// Must run before OBS shuts its browser down.
	void closeChat()
	{
		autoLoadBlocked = true;
		releaseBrowser();
	}

	// Every OBS profile has its own Twitch login, so the chat is closed and loaded again.
	void profileChanging()
	{
		reloadAfterProfileChange = browser != nullptr;
		releaseBrowser();
	}

	void profileChanged()
	{
		if (reloadAfterProfileChange)
			loadChat();
		reloadAfterProfileChange = false;
	}

protected:
	void showEvent(QShowEvent *event) override
	{
		QWidget::showEvent(event);
		QTimer::singleShot(0, this, [this]() { autoLoadChat(); });
	}

	bool event(QEvent *event) override
	{
		// OBS sends this when the user closes the dock. Closing destroys the native window of the browser,
		// and using that browser afterwards would crash OBS.
		if (event->type() == static_cast<QEvent::Type>(QEvent::User + QEvent::Close))
			releaseBrowser();
		return QWidget::event(event);
	}

private:
	QString channel;
	QVBoxLayout *layout = nullptr;
	QWidget *placeholder = nullptr;
	QLabel *placeholderLabel = nullptr;
	QCefWidget *browser = nullptr;
	QCefCookieManager *cookies = nullptr;
	bool autoLoadBlocked = false;
	bool autoLoadPending = false;
	bool browserStartPending = false;
	bool reloadAfterProfileChange = false;
	bool releasingBrowser = false;

	void releaseBrowser()
	{
		if (releasingBrowser)
			return;

		// Deleting the browser runs an event loop until it is closed, so nothing may use or load it meanwhile.
		releasingBrowser = true;
		QCefWidget *closingBrowser = browser;
		browser = nullptr;
		delete closingBrowser;
		releasingBrowser = false;
		if (cookies)
			cookies->FlushStore();
		delete cookies;
		cookies = nullptr;
		placeholderLabel->setText("Der Chat ist noch nicht geladen.");
		placeholder->show();
	}

	std::string chatUrl() const
	{
		return "https://www.twitch.tv/popout/" + QUrl::toPercentEncoding(channel).toStdString() + "/chat";
	}
};

ChatDockWidget *dock = nullptr;
class SharedChatStatsDock;
SharedChatStatsDock *statsDock = nullptr;

// OBS wraps plugin widgets in a QDockWidget. Showing only the inner widget leaves a closed dock closed.
void revealDock(QWidget *widget)
{
	for (QWidget *parent = widget; parent; parent = parent->parentWidget()) {
		if (auto *dockWidget = qobject_cast<QDockWidget *>(parent)) {
			dockWidget->show();
			dockWidget->raise();
			return;
		}
	}
}

QString normalizedLogin(QString value)
{
	value = value.trimmed().toLower();
	if (value.startsWith(u'#'))
		value.remove(0, 1);
	return value;
}

bool validLogin(const QString &login)
{
	static const QRegularExpression pattern("\\A[a-z0-9_]{1,25}\\z");
	return pattern.match(login).hasMatch();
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
			if (validLogin(normalizedLogin(value)))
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
	if (!validLogin(channel))
		channel = obsTwitchLogin();

	if (channel.isEmpty() && prompt) {
		bool ok = false;
		channel = QInputDialog::getText(nullptr, "BSTTC", "Twitch-Kanal:", QLineEdit::Normal, QString(), &ok);
		channel = normalizedLogin(channel);
		if (!ok || !validLogin(channel))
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
		statusLabel->setTextFormat(Qt::PlainText);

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
	QList<std::function<void(const TwitchApiSettings &)>> waitingForToken;

	void updateConnectionState()
	{
		const TwitchApiSettings apiSettings = loadTwitchApiSettings();
		const bool connected = !apiSettings.clientId.isEmpty() && !apiSettings.accessToken.isEmpty();
		setConnectionState(connected, connected ? "Zuschauerzahlen verbunden" : "Zuschauerzahlen nicht verbunden");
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
			row->setTextFormat(Qt::PlainText);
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

	using TokenCallback = std::function<void(const TwitchApiSettings &)>;

	void loginExpired()
	{
		blog(LOG_WARNING, "[bsttc] Twitch rejected the login, a new connection is needed");
		TwitchApiSettings apiSettings = loadTwitchApiSettings();
		apiSettings.accessToken.clear();
		apiSettings.refreshToken.clear();
		apiSettings.accessTokenExpiresAt = 0;
		saveTwitchApiSettings(apiSettings);
		updateConnectionState();
		renderEmpty("Twitch-Verbindung abgelaufen. Bitte erneut verbinden.");
	}

	// Twitch accepts a refresh token only once, so parallel requests share one refresh.
	void refreshAccessToken(const TwitchApiSettings &apiSettings, const TokenCallback &callback)
	{
		if (apiSettings.clientId.isEmpty() || apiSettings.refreshToken.isEmpty()) {
			loginExpired();
			return;
		}

		waitingForToken.append(callback);
		if (waitingForToken.size() > 1)
			return;

		setStatus("Twitch Token wird erneuert...");
		QUrlQuery form;
		form.addQueryItem("client_id", apiSettings.clientId);
		form.addQueryItem("grant_type", "refresh_token");
		form.addQueryItem("refresh_token", apiSettings.refreshToken);
		const QList<QPair<QByteArray, QByteArray>> headers = {
			{"Content-Type", "application/x-www-form-urlencoded"},
		};
		winHttpRequestJsonAsync(this, "POST", QUrl("https://id.twitch.tv/oauth2/token"),
					form.toString(QUrl::FullyEncoded).toUtf8(), headers,
					[this, apiSettings](const HttpJsonResult &result) { finishTokenRefresh(apiSettings, result); });
	}

	void finishTokenRefresh(const TwitchApiSettings &used, const HttpJsonResult &result)
	{
		const QList<TokenCallback> callbacks = waitingForToken;
		waitingForToken.clear();

		TwitchApiSettings updated = loadTwitchApiSettings();
		const bool reconnected = updated.refreshToken != used.refreshToken;
		if (!reconnected) {
			if (result.statusCode == 400 || result.statusCode == 401) {
				loginExpired();
				return;
			}
			const QString accessToken = normalizedAccessToken(result.json.value("access_token").toString());
			if (!result.error.isEmpty() || result.statusCode != 200 || accessToken.isEmpty()) {
				renderEmpty("Twitch Token konnte nicht erneuert werden: " + httpErrorMessage(result));
				return;
			}

			updated.accessToken = accessToken;
			const QString refreshToken = result.json.value("refresh_token").toString();
			if (!refreshToken.isEmpty())
				updated.refreshToken = refreshToken;
			const int expiresIn = result.json.value("expires_in").toInt();
			updated.accessTokenExpiresAt = expiresIn > 0 ? QDateTime::currentSecsSinceEpoch() + expiresIn - 60 : 0;
			saveTwitchApiSettings(updated);
		}

		updateConnectionState();
		if (updated.accessToken.isEmpty()) {
			renderEmpty("Twitch nicht verbunden. Im BSTTC-Menü verbinden.");
			return;
		}
		for (const TokenCallback &callback : callbacks)
			callback(updated);
	}

	void withAccessToken(const TokenCallback &callback)
	{
		const TwitchApiSettings apiSettings = loadTwitchApiSettings();
		if (apiSettings.clientId.isEmpty() || apiSettings.accessToken.isEmpty()) {
			renderEmpty("Twitch nicht verbunden. Im BSTTC-Menü verbinden.");
			return;
		}

		if (tokenNeedsRefresh(apiSettings))
			refreshAccessToken(apiSettings, callback);
		else
			callback(apiSettings);
	}

	void getJson(const QUrl &url, const std::function<void(const QJsonObject &)> &callback)
	{
		withAccessToken([this, url, callback](const TwitchApiSettings &apiSettings) {
			requestJson(url, apiSettings, true, callback);
		});
	}

	void requestJson(const QUrl &url, const TwitchApiSettings &apiSettings, bool retryLogin,
			 const std::function<void(const QJsonObject &)> &callback)
	{
		const QList<QPair<QByteArray, QByteArray>> headers = {
			{"Client-Id", apiSettings.clientId.toUtf8()},
			{"Authorization", ("Bearer " + apiSettings.accessToken).toUtf8()},
		};
		winHttpRequestJsonAsync(
			this, "GET", url, {}, headers, [this, url, apiSettings, retryLogin, callback](const HttpJsonResult &result) {
				if (!result.error.isEmpty()) {
					renderEmpty("Twitch Netzwerkfehler: " + result.error);
					return;
				}
				if (result.statusCode == 401) {
					handleRejectedToken(url, apiSettings, retryLogin, callback);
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
	}

	void handleRejectedToken(const QUrl &url, const TwitchApiSettings &rejected, bool retryLogin,
				 const std::function<void(const QJsonObject &)> &callback)
	{
		const TokenCallback retry = [this, url, callback](const TwitchApiSettings &apiSettings) {
			requestJson(url, apiSettings, false, callback);
		};

		const TwitchApiSettings current = loadTwitchApiSettings();
		if (!retryLogin)
			loginExpired();
		else if (!current.accessToken.isEmpty() && current.accessToken != rejected.accessToken)
			retry(current);
		else
			refreshAccessToken(current, retry);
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
		if (reveal)
			revealDock(dock);
		return true;
	}

	const QString channel = configuredChannel(prompt);
	if (channel.isEmpty() && prompt)
		return false;

	dock = new ChatDockWidget(channel);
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
		revealDock(dock);
	return true;
}

bool registerStatsDock(bool reveal)
{
	if (!QApplication::instance()) {
		blog(LOG_WARNING, "[bsttc] Qt application instance not available");
		return false;
	}

	if (statsDock) {
		if (reveal)
			revealDock(statsDock);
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
		revealDock(statsDock);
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
	if (!validLogin(channel)) {
		QMessageBox::warning(QApplication::activeWindow(), "BSTTC",
				     "Das ist kein gültiger Kanalname. Erlaubt sind Buchstaben, Ziffern und Unterstriche.");
		return;
	}

	settings.beginGroup(kSettingsGroup);
	settings.setValue("channel", channel);
	settings.endGroup();
	settings.sync();

	if (registerChatDock(false, true))
		dock->setChannelName(channel);

	if (statsDock)
		statsDock->refresh();
}

void testHighlightCallback(void *)
{
	if (registerChatDock(true, true))
		dock->testHighlight();
}

void loadChatCallback(void *)
{
	if (registerChatDock(true, true))
		dock->loadChat();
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
	statusLabel->setTextFormat(Qt::PlainText);
	auto *codeLabel = new QLabel("Code: -", &dialog);
	codeLabel->setTextFormat(Qt::PlainText);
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
				      blog(LOG_INFO, "[bsttc] Twitch connected");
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
				      const QUrl verificationUrl(verificationUri);
				      if (verificationUrl.scheme() != "https" ||
					  (verificationUrl.host() != "twitch.tv" && !verificationUrl.host().endsWith(".twitch.tv")))
					      verificationUri.clear();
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

void disconnectTwitch()
{
	TwitchApiSettings apiSettings = loadTwitchApiSettings();
	const QString accessToken = apiSettings.accessToken;
	apiSettings.accessToken.clear();
	apiSettings.refreshToken.clear();
	apiSettings.accessTokenExpiresAt = 0;
	saveTwitchApiSettings(apiSettings);
	if (statsDock)
		statsDock->refresh();
	if (accessToken.isEmpty())
		return;

	QUrlQuery form;
	form.addQueryItem("client_id", apiSettings.clientId);
	form.addQueryItem("token", accessToken);
	winHttpRequestJsonAsync(QApplication::instance(), "POST", QUrl("https://id.twitch.tv/oauth2/revoke"),
				form.toString(QUrl::FullyEncoded).toUtf8(),
				{{"Content-Type", "application/x-www-form-urlencoded"}}, [](const HttpJsonResult &result) {
					blog(LOG_INFO, "[bsttc] Twitch disconnected, token revocation returned HTTP %d", result.statusCode);
				});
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

void highlightSettingsCallback(void *)
{
	HighlightStyle style = loadHighlightStyle();
	QWidget *parent = dock ? dock : QApplication::activeWindow();
	if (!editHighlightStyle(parent, style))
		return;

	saveHighlightStyle(style);

	if (dock)
		dock->applyHighlightStyle();
}

QGroupBox *createEmoteOptions(QWidget *parent)
{
	auto *group = new QGroupBox("Zusätzliche Emotes im Chat", parent);
	auto *layout = new QVBoxLayout(group);
	const QList<QPair<QString, int>> options = {
		{"BetterTTV", kEmotesBttv},
		{"7TV", kEmotes7tv},
		{"FrankerFaceZ", kEmotesFfz},
	};
	const int providers = loadEmoteProviders();
	for (const auto &option : options) {
		const int provider = option.second;
		auto *check = new QCheckBox(option.first, group);
		check->setChecked(providers & provider);
		QObject::connect(check, &QCheckBox::toggled, [provider](bool checked) {
			const int current = loadEmoteProviders();
			saveEmoteProviders(checked ? current | provider : current & ~provider);
			if (dock)
				dock->applyEmoteProviders();
		});
		layout->addWidget(check);
	}

	auto *note = new QLabel("Lädt das Skript von BetterTTV in den Chat. Es läuft dort mit deiner Twitch-Anmeldung, "
				"wie die Browser-Erweiterung.",
				group);
	note->setWordWrap(true);
	layout->addWidget(note);
	return group;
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
	auto *disconnectButton = new QPushButton("Twitch trennen", &dialog);
	auto *autoLoadCheck = new QCheckBox("Chat nach OBS-Start automatisch laden", &dialog);
	autoLoadCheck->setChecked(loadAutoLoadChatEnabled());

	layout->addWidget(loadChatButton);
	layout->addWidget(channelButton);
	layout->addWidget(highlightButton);
	layout->addWidget(testButton);
	layout->addWidget(statsButton);
	layout->addWidget(apiButton);
	layout->addWidget(disconnectButton);
	layout->addWidget(autoLoadCheck);
	layout->addWidget(createEmoteOptions(&dialog));

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
	layout->addWidget(buttons);

	QObject::connect(loadChatButton, &QPushButton::clicked, []() { loadChatCallback(nullptr); });
	QObject::connect(channelButton, &QPushButton::clicked, []() { setChannelCallback(nullptr); });
	QObject::connect(highlightButton, &QPushButton::clicked, []() { highlightSettingsCallback(nullptr); });
	QObject::connect(testButton, &QPushButton::clicked, []() { testHighlightCallback(nullptr); });
	QObject::connect(statsButton, &QPushButton::clicked, []() { showStatsDockCallback(nullptr); });
	QObject::connect(apiButton, &QPushButton::clicked, []() { configureTwitchApiCallback(nullptr); });
	QObject::connect(disconnectButton, &QPushButton::clicked, []() { disconnectTwitch(); });
	QObject::connect(autoLoadCheck, &QCheckBox::toggled, [](bool checked) { saveAutoLoadChatEnabled(checked); });
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

	dialog.exec();
}

void frontendEventCallback(enum obs_frontend_event event, void *)
{
	if (event == OBS_FRONTEND_EVENT_FINISHED_LOADING) {
		startupFinished = true;
		registerChatDock(false, false);
		registerStatsDock(false);
		if (consumeAutoLoadCrashGuard()) {
			blog(LOG_WARNING, "[bsttc] Skipped automatic chat load because OBS did not exit cleanly");
			if (dock)
				dock->blockAutoLoad();
		} else if (dock) {
			dock->autoLoadChat();
		}
	} else if (event == OBS_FRONTEND_EVENT_PROFILE_CHANGING) {
		if (dock)
			dock->profileChanging();
	} else if (event == OBS_FRONTEND_EVENT_PROFILE_CHANGED) {
		if (dock)
			dock->profileChanged();
	} else if (event == OBS_FRONTEND_EVENT_EXIT) {
		// The browser has to be gone before OBS shuts obs-browser down.
		startupFinished = false;
		stopHttpDelivery();
		if (dock)
			dock->closeChat();
		delete browserPanels;
		browserPanels = nullptr;
		setAutoLoadCrashGuard(false);
	}
}
} // namespace

bool obs_module_load(void)
{
#ifndef _WIN32
	blog(LOG_WARNING, "[bsttc] This plugin is Windows-only");
	return false;
#else
	migratePlainTextTokens();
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
	return "Adds a native OBS dock hosting Twitch's real web chat and highlights Shared Chat messages from the current channel.";
}
