#include <obs-module.h>
#include <obs-frontend-api.h>

#include <QApplication>
#include <QAbstractItemView>
#include <QAbstractSocket>
#include <QDateTime>
#include <QEventLoop>
#include <QFormLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSslSocket>
#include <QTextDocument>
#include <QVBoxLayout>
#include <util/config-file.h>

#include <algorithm>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-shared-chat-highlighter", "en-US")

namespace {
constexpr auto *kDockId = "obs_shared_chat_highlighter_dock";
constexpr auto *kSettingsGroup = "obs-shared-chat-highlighter";

QString normalizedLogin(QString value)
{
	value = value.trimmed().toLower();
	if (value.startsWith(u'#'))
		value.remove(0, 1);
	return value;
}

QString unescapeIrcTagValue(const QString &value)
{
	QString out;
	out.reserve(value.size());

	for (int i = 0; i < value.size(); ++i) {
		if (value[i] != u'\\' || i + 1 >= value.size()) {
			out.append(value[i]);
			continue;
		}

		const QChar next = value[++i];
		if (next == u's')
			out.append(u' ');
		else if (next == u':')
			out.append(u';');
		else if (next == u'r')
			out.append(u'\r');
		else if (next == u'n')
			out.append(u'\n');
		else
			out.append(next);
	}

	return out;
}

QHash<QString, QString> parseTags(const QString &line)
{
	QHash<QString, QString> tags;
	if (!line.startsWith(u'@'))
		return tags;

	const int end = line.indexOf(u' ');
	if (end <= 1)
		return tags;

	const QStringView tagView = QStringView(line).mid(1, end - 1);
	for (const QStringView part : tagView.split(u';')) {
		const int equals = part.indexOf(u'=');
		if (equals < 0) {
			tags.insert(part.toString(), QString());
			continue;
		}

		const QString key = part.left(equals).toString();
		const QString value = unescapeIrcTagValue(part.mid(equals + 1).toString());
		tags.insert(key, value);
	}

	return tags;
}

QString htmlEscape(const QString &text)
{
	return text.toHtmlEscaped();
}

class ChatDock final : public QWidget {
public:
	ChatDock()
	{
		setObjectName("SharedChatHighlighterDock");

		channelInput = new QLineEdit(this);
		channelInput->setPlaceholderText("dein_twitch_kanal");

		roomIdInput = new QLineEdit(this);
		roomIdInput->setPlaceholderText("numerische Twitch Channel-ID");

		botLoginInput = new QLineEdit(this);
		botLoginInput->setPlaceholderText("bot_login");

		tokenInput = new QLineEdit(this);
		tokenInput->setPlaceholderText("wird aus OBS Twitch-Login uebernommen");
		tokenInput->setEchoMode(QLineEdit::Password);

		useObsAccountButton = new QPushButton("OBS Twitch-Konto verwenden", this);
		connectButton = new QPushButton("Verbinden", this);
		disconnectButton = new QPushButton("Trennen", this);
		disconnectButton->setEnabled(false);
		sampleButton = new QPushButton("Beispiel testen", this);

		statusLabel = new QLabel("Nicht verbunden", this);
		statusLabel->setWordWrap(true);

		chatList = new QListWidget(this);
		chatList->setSelectionMode(QAbstractItemView::NoSelection);
		chatList->setUniformItemSizes(false);
		chatList->setStyleSheet(
			"QListWidget { background: #111318; color: #f4f4f5; border: 1px solid #2a2f3a; }"
			"QListWidget::item { padding: 5px 8px; border-bottom: 1px solid #232733; }");

		rawLog = new QPlainTextEdit(this);
		rawLog->setReadOnly(true);
		rawLog->setMaximumBlockCount(300);
		rawLog->setVisible(false);

		auto *form = new QFormLayout;
		form->addRow("Kanal", channelInput);
		form->addRow("Eigene Channel-ID", roomIdInput);
		form->addRow("Bot Login", botLoginInput);
		form->addRow("OAuth Token", tokenInput);

		auto *buttons = new QHBoxLayout;
		buttons->addWidget(useObsAccountButton);
		buttons->addWidget(connectButton);
		buttons->addWidget(disconnectButton);
		buttons->addWidget(sampleButton);

		auto *layout = new QVBoxLayout(this);
		layout->addLayout(form);
		layout->addLayout(buttons);
		layout->addWidget(statusLabel);
		layout->addWidget(chatList, 1);
		layout->addWidget(rawLog);

		socket = new QSslSocket(this);

		QObject::connect(connectButton, &QPushButton::clicked, this, [this]() { connectToTwitch(); });
		QObject::connect(useObsAccountButton, &QPushButton::clicked, this, [this]() { loadObsTwitchAccount(true); });
		QObject::connect(disconnectButton, &QPushButton::clicked, this, [this]() { disconnectFromTwitch(); });
		QObject::connect(sampleButton, &QPushButton::clicked, this, [this]() { addSampleMessages(); });
		QObject::connect(socket, &QSslSocket::encrypted, this, [this]() { authenticateAndJoin(); });
		QObject::connect(socket, &QSslSocket::readyRead, this, [this]() { readIncomingData(); });
		QObject::connect(socket, &QSslSocket::disconnected, this, [this]() { setConnected(false, "Getrennt"); });
		QObject::connect(socket, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
			statusLabel->setText("Verbindungsfehler: " + socket->errorString());
			setConnected(false);
		});

		loadSettings();
		loadObsTwitchAccount(false);
	}

	~ChatDock() override
	{
		saveSettings();
		disconnectFromTwitch();
	}

private:
	QLineEdit *channelInput = nullptr;
	QLineEdit *roomIdInput = nullptr;
	QLineEdit *botLoginInput = nullptr;
	QLineEdit *tokenInput = nullptr;
	QPushButton *useObsAccountButton = nullptr;
	QPushButton *connectButton = nullptr;
	QPushButton *disconnectButton = nullptr;
	QPushButton *sampleButton = nullptr;
	QLabel *statusLabel = nullptr;
	QListWidget *chatList = nullptr;
	QPlainTextEdit *rawLog = nullptr;
	QSslSocket *socket = nullptr;
	QString buffer;

	void loadSettings()
	{
		QSettings settings;
		settings.beginGroup(kSettingsGroup);
		channelInput->setText(settings.value("channel").toString());
		roomIdInput->setText(settings.value("ownRoomId").toString());
		botLoginInput->setText(settings.value("botLogin").toString());
		settings.endGroup();
	}

	void saveSettings()
	{
		QSettings settings;
		settings.beginGroup(kSettingsGroup);
		settings.setValue("channel", normalizedLogin(channelInput->text()));
		settings.setValue("ownRoomId", roomIdInput->text().trimmed());
		settings.setValue("botLogin", normalizedLogin(botLoginInput->text()));
		settings.endGroup();
	}

	void setConnected(bool connected, const QString &message = QString())
	{
		useObsAccountButton->setEnabled(!connected);
		connectButton->setEnabled(!connected);
		disconnectButton->setEnabled(connected);
		channelInput->setEnabled(!connected);
		roomIdInput->setEnabled(!connected);
		botLoginInput->setEnabled(!connected);
		tokenInput->setEnabled(!connected);
		if (!message.isEmpty())
			statusLabel->setText(message);
	}

	QString configString(config_t *config, const char *section, const char *name) const
	{
		if (!config)
			return {};

		const char *value = config_get_string(config, section, name);
		return value ? QString::fromUtf8(value) : QString();
	}

	QString twitchConfigValue(const char *name) const
	{
		const char *sections[] = {"Twitch", "Twitch - RTMPS", "Twitch VOD Track"};
		config_t *configs[] = {
			obs_frontend_get_user_config(),
			obs_frontend_get_app_config(),
			obs_frontend_get_profile_config(),
		};

		for (config_t *config : configs) {
			for (const char *section : sections) {
				const QString value = configString(config, section, name);
				if (!value.isEmpty())
					return value;
			}
		}

		return {};
	}

	bool validateTwitchToken(const QString &token, QString &login, QString &userId, QString &errorMessage)
	{
		QString bearer = token.trimmed();
		if (bearer.startsWith("oauth:", Qt::CaseInsensitive))
			bearer.remove(0, 6);

		QNetworkAccessManager manager;
		QNetworkRequest request(QUrl("https://id.twitch.tv/oauth2/validate"));
		request.setRawHeader("Authorization", ("OAuth " + bearer).toUtf8());

		QNetworkReply *reply = manager.get(request);
		QEventLoop loop;
		QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
		loop.exec();

		const QByteArray body = reply->readAll();
		const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		const auto networkError = reply->error();
		const QString networkErrorText = reply->errorString();
		reply->deleteLater();

		if (networkError != QNetworkReply::NoError || status < 200 || status >= 300) {
			errorMessage = QString("Twitch-Token konnte nicht validiert werden (%1).").arg(networkErrorText);
			return false;
		}

		const QJsonDocument doc = QJsonDocument::fromJson(body);
		const QJsonObject object = doc.object();
		login = object.value("login").toString();
		userId = object.value("user_id").toString();

		if (login.isEmpty() || userId.isEmpty()) {
			errorMessage = "Twitch-Antwort enthielt keinen Login oder keine User-ID.";
			return false;
		}

		return true;
	}

	bool loadObsTwitchAccount(bool showStatus)
	{
		QString token = twitchConfigValue("Token");
		if (token.isEmpty()) {
			if (showStatus)
				statusLabel->setText("OBS-Twitch-Token nicht gefunden. Bitte in OBS unter Stream mit Twitch verbinden.");
			return false;
		}

		QString login = twitchConfigValue("Name");
		QString userId;
		QString errorMessage;
		if (!validateTwitchToken(token, login, userId, errorMessage)) {
			if (showStatus)
				statusLabel->setText(errorMessage + " Bitte Twitch in OBS neu verbinden.");
			return false;
		}

		channelInput->setText(login);
		roomIdInput->setText(userId);
		botLoginInput->setText(login);
		tokenInput->setText(token);
		if (showStatus)
			statusLabel->setText("OBS-Twitch-Konto uebernommen: " + login);
		return true;
	}

	void connectToTwitch()
	{
		saveSettings();
		if (tokenInput->text().trimmed().isEmpty())
			loadObsTwitchAccount(false);

		const QString channel = normalizedLogin(channelInput->text());
		const QString roomId = roomIdInput->text().trimmed();
		const QString login = normalizedLogin(botLoginInput->text());
		QString token = tokenInput->text().trimmed();

		if (channel.isEmpty() || roomId.isEmpty() || login.isEmpty() || token.isEmpty()) {
			statusLabel->setText("OBS-Twitch-Konto konnte nicht uebernommen werden. Bitte in OBS mit Twitch verbinden.");
			return;
		}

		if (!token.startsWith("oauth:", Qt::CaseInsensitive))
			token.prepend("oauth:");

		buffer.clear();
		socket->abort();
		socket->setProperty("channel", channel);
		socket->setProperty("login", login);
		socket->setProperty("token", token);
		statusLabel->setText("Verbinde zu Twitch IRC...");
		setConnected(true);
		socket->connectToHostEncrypted("irc.chat.twitch.tv", 6697);
	}

	void disconnectFromTwitch()
	{
		if (socket->state() != QAbstractSocket::UnconnectedState)
			socket->disconnectFromHost();
		setConnected(false, "Getrennt");
	}

	void sendLine(const QString &line)
	{
		const QByteArray data = (line + "\r\n").toUtf8();
		socket->write(data);
	}

	void authenticateAndJoin()
	{
		const QString channel = socket->property("channel").toString();
		const QString login = socket->property("login").toString();
		const QString token = socket->property("token").toString();

		sendLine("PASS " + token);
		sendLine("NICK " + login);
		sendLine("CAP REQ :twitch.tv/tags twitch.tv/commands");
		sendLine("JOIN #" + channel);
		statusLabel->setText("Verbunden mit #" + channel);
	}

	void readIncomingData()
	{
		buffer += QString::fromUtf8(socket->readAll());
		int lineEnd = -1;
		while ((lineEnd = buffer.indexOf("\r\n")) >= 0) {
			const QString line = buffer.left(lineEnd);
			buffer.remove(0, lineEnd + 2);
			handleIrcLine(line);
		}
	}

	void handleIrcLine(const QString &line)
	{
		if (line.isEmpty())
			return;

		rawLog->appendPlainText(line);

		if (line.startsWith("PING")) {
			sendLine("PONG :tmi.twitch.tv");
			return;
		}

		if (line.contains("Login authentication failed")) {
			statusLabel->setText("Login fehlgeschlagen. Token und Bot Login pruefen.");
			return;
		}

		if (!line.contains(" PRIVMSG "))
			return;

		const auto tags = parseTags(line);
		const QString displayName = tags.value("display-name", senderFromPrefix(line));
		const QString text = messageText(line);
		if (text.isEmpty())
			return;

		const QString ownRoomId = roomIdInput->text().trimmed();
		const QString sourceRoomId = tags.value("source-room-id", tags.value("room-id"));
		const bool fromOwnChannel = !ownRoomId.isEmpty() && sourceRoomId == ownRoomId;

		addChatMessage(displayName, text, fromOwnChannel, sourceRoomId);
	}

	QString senderFromPrefix(const QString &line) const
	{
		static const QRegularExpression senderRegex(R"(:([^! ]+)!)");
		const auto match = senderRegex.match(line);
		return match.hasMatch() ? match.captured(1) : "unknown";
	}

	QString messageText(const QString &line) const
	{
		const int commandPos = line.indexOf(" PRIVMSG ");
		if (commandPos < 0)
			return {};

		const int textPos = line.indexOf(" :", commandPos + 9);
		if (textPos >= 0)
			return line.mid(textPos + 2);

		const int compactTextPos = line.indexOf(':', commandPos + 9);
		if (compactTextPos >= 0)
			return line.mid(compactTextPos + 1);

		return {};
	}

	void addChatMessage(const QString &displayName, const QString &text, bool fromOwnChannel, const QString &sourceRoomId)
	{
		auto *item = new QListWidgetItem(chatList);
		auto *label = new QLabel(chatList);
		label->setWordWrap(true);
		label->setTextInteractionFlags(Qt::TextSelectableByMouse);

		const QString weight = fromOwnChannel ? "800" : "400";
		const QString marker = fromOwnChannel ? " <span style='color:#45d483'>(dein Kanal)</span>" : "";
		label->setText(QString(
				       "<div style='font-size:13px; line-height:1.35; font-weight:%1;'>"
				       "<span style='color:#9bd1ff;'>%2</span>%3"
				       "<span style='color:#77808e;'> [%4]</span><br/>"
				       "<span style='color:#f4f4f5;'>%5</span>"
				       "</div>")
				       .arg(weight, htmlEscape(displayName), marker, htmlEscape(sourceRoomId), htmlEscape(text)));

		item->setSizeHint(label->sizeHint());
		chatList->setItemWidget(item, label);
		chatList->scrollToBottom();

		while (chatList->count() > 250)
			delete chatList->takeItem(0);
	}

	void addSampleMessages()
	{
		const QString ownRoomId = roomIdInput->text().trimmed().isEmpty() ? "123456" : roomIdInput->text().trimmed();
		roomIdInput->setText(ownRoomId);
		addChatMessage("ViewerAusFremdemKanal", "Normale Shared-Chat-Nachricht.", false, "999999");
		addChatMessage("ViewerAusDeinemKanal", "Diese Nachricht wird fett hervorgehoben.", true, ownRoomId);
	}
};

ChatDock *dock = nullptr;
} // namespace

bool obs_module_load(void)
{
	if (!QApplication::instance()) {
		blog(LOG_WARNING, "[shared-chat-highlighter] Qt application instance not available");
		return false;
	}

	dock = new ChatDock();
	if (!obs_frontend_add_dock_by_id(kDockId, "Twitch Shared Chat Highlighter", dock)) {
		delete dock;
		dock = nullptr;
		blog(LOG_WARNING, "[shared-chat-highlighter] Could not add dock");
		return false;
	}

	blog(LOG_INFO, "[shared-chat-highlighter] loaded");
	return true;
}

void obs_module_unload(void)
{
	obs_frontend_remove_dock(kDockId);
	delete dock;
	dock = nullptr;
	blog(LOG_INFO, "[shared-chat-highlighter] unloaded");
}

const char *obs_module_name(void)
{
	return "Twitch Shared Chat Highlighter";
}

const char *obs_module_description(void)
{
	return "Native OBS dock that highlights Twitch Shared Chat messages originating from your channel.";
}
