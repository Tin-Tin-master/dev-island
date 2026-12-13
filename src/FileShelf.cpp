#include "FileShelf.h"
#include <QCryptographicHash>
#include <QClipboard>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QProcess>
#include <QStandardPaths>
#include <QDir>
#include <QDrag>
#include <QFileInfo>
#include <QIcon>
#include <QFutureWatcher>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QTemporaryFile>
#include <QtConcurrentRun>
#include <QMimeData>
#include <QMimeDatabase>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <algorithm>

namespace {
QString keyFor(const QUrl &url)
{
    return QString::fromLatin1(QCryptographicHash::hash(url.toEncoded(), QCryptographicHash::Sha256).toHex());
}

bool supportsRaster(QFile &input, QImageReader &reader)
{
    constexpr qint64 maxSourceBytes = 32 * 1024 * 1024;
    constexpr qint64 maxPixels = 20000000;
    if (!input.isOpen() || input.size() < 1 || input.size() > maxSourceBytes) return false;
    reader.setDecideFormatFromContent(true);
    const auto format = reader.format().toLower();
    static const QList<QByteArray> formats{"png", "jpeg", "bmp", "webp", "tiff", "gif"};
    if (!formats.contains(format)) return false;
    const auto size = reader.size();
    return size.width() > 0 && size.height() > 0 && qint64(size.width()) * size.height() <= maxPixels;
}

struct ConversionResult { QUrl file; QString error; };

ConversionResult saveImageCopy(const QString &path, const QByteArray &format)
{
    QFile input(path);
    const auto invalid = FileShelf::tr("Choose a supported raster image up to 20 megapixels and 32 MiB.");
    if (!input.open(QIODevice::ReadOnly)) return {{}, FileShelf::tr("Could not open the original image.")};
    QImageReader reader(&input);
    if (!supportsRaster(input, reader)) return {{}, invalid};
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (image.isNull()) return {{}, FileShelf::tr("Could not decode this image.")};
    if (format == "jpeg" && image.hasAlphaChannel()) {
        QImage opaque(image.size(), QImage::Format_RGB32);
        if (opaque.isNull()) return {{}, FileShelf::tr("Not enough memory for this copy.")};
        opaque.fill(Qt::white);
        { QPainter painter(&opaque); painter.drawImage(0, 0, image); }
        image = std::move(opaque);
    }
    const QFileInfo source(path);
    const auto directory = source.absoluteDir();
    QTemporaryFile temporary(directory.filePath(".dev-island-image-XXXXXX"));
    if (!temporary.open()) return {{}, FileShelf::tr("Cannot create a copy in this folder.")};
    {
        QImageWriter writer(&temporary, format);
        if (format == "jpeg") writer.setQuality(90);
        if (!writer.write(image) || !temporary.flush()) return {{}, FileShelf::tr("Could not save the image copy.")};
    }
    // On Linux a QTemporaryFile may initially have only an unnamed inode.
    // Materialize its name before close, then publish the completed file.
    const auto temporaryPath = temporary.fileName();
    if (temporaryPath.isEmpty()) return {{}, FileShelf::tr("Cannot create a copy in this folder.")};
    temporary.close();
    const QString stem = source.completeBaseName() + QStringLiteral(" (converted");
    const auto suffix = format == "jpeg" ? QStringLiteral(").jpg") : QStringLiteral(").png");
    for (int n = 1; n <= 1000; ++n) {
        const auto name = stem + (n == 1 ? QString{} : ' ' + QString::number(n)) + suffix;
        const auto output = directory.filePath(name);
        // QFile::rename refuses replacement. Both names are in the source directory.
        if (QFile::rename(temporaryPath, output)) {
            temporary.setAutoRemove(false);
            return {QUrl::fromLocalFile(output), {}};
        }
        const QFileInfo collision(output);
        if (!collision.exists() && !collision.isSymLink()) break;
    }
    return {{}, FileShelf::tr("Could not create a new image beside the original.")};
}

}

FileShelf::FileShelf(QString settingsPath, QObject *parent)
    : QObject(parent), m_settingsPath(std::move(settingsPath)),
      m_shareHelper(QStandardPaths::findExecutable("kdeconnect-handler"))
{
}

void FileShelf::setError(const QString &message)
{
    if (m_error == message) return;
    m_error = message;
    emit errorChanged();
}

void FileShelf::refresh()
{
    QSettings settings(m_settingsPath, QSettings::IniFormat);
    settings.beginGroup("files");
    QVariantList entries;
    for (const auto &key : settings.childKeys()) {
        const auto url = settings.value(key).toUrl();
        if (!url.isLocalFile() || !url.host().isEmpty() || key != keyFor(url)) continue;
        entries.append(QVariantMap{{"url", url}, {"name", QFileInfo(url.toLocalFile()).fileName()}});
    }
    if (entries != m_entries) {
        m_entries = entries;
        emit changed();
    }
}

bool FileShelf::add(const QList<QUrl> &urls)
{
    QSettings settings(m_settingsPath, QSettings::IniFormat);
    settings.beginGroup("files");
    bool accepted = false;
    for (const auto &url : urls) {
        if (!url.isLocalFile() || !url.host().isEmpty()) continue;
        const QFileInfo file(url.toLocalFile());
        if (!file.isAbsolute() || !file.exists()) continue;
        const auto local = QUrl::fromLocalFile(QDir::cleanPath(file.absoluteFilePath()));
        settings.setValue(keyFor(local), local);
        accepted = true;
    }
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        setError(tr("Could not save the shelf."));
        return false;
    }
    setError(accepted ? QString() : tr("Choose a local file or folder."));
    refresh();
    return accepted;
}

bool FileShelf::forget(const QUrl &url)
{
    QSettings settings(m_settingsPath, QSettings::IniFormat);
    settings.remove("files/" + keyFor(url));
    settings.sync();
    const bool saved = settings.status() == QSettings::NoError;
    setError(saved ? QString() : tr("Could not remove the shelf reference."));
    refresh();
    return saved;
}

bool FileShelf::isConvertibleImage(const QUrl &url) const
{
    const auto matches = [&url](const QVariant &entry) { return entry.toMap().value("url").toUrl() == url; };
    if (!std::any_of(m_entries.cbegin(), m_entries.cend(), matches)) return false;
    const auto path = url.toLocalFile();
    if (!QFileInfo(path).isFile()) return false;
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly)) return false;
    QImageReader reader(&input);
    return supportsRaster(input, reader);
}

bool FileShelf::convertImage(const QUrl &url, const QString &format)
{
    if (m_converting) return false;
    if (format != "png" && format != "jpeg") {
        setError(tr("Choose PNG or JPEG."));
        return false;
    }
    if (currentFiles({url}).isEmpty()) return false;
    if (!isConvertibleImage(url)) {
        setError(tr("Choose a supported raster image up to 20 megapixels and 32 MiB."));
        return false;
    }
    m_converting = true;
    m_conversionNote = tr("Saving an image copy…");
    emit conversionChanged();
    auto *watch = new QFutureWatcher<ConversionResult>(this);
    connect(watch, &QFutureWatcher<ConversionResult>::finished, this, [this, watch] {
        const auto result = watch->result();
        watch->deleteLater();
        m_converting = false;
        m_conversionNote.clear();
        if (result.error.isEmpty()) {
            add({result.file});
            m_conversionNote = tr("Saved %1 beside the original.").arg(QFileInfo(result.file.toLocalFile()).fileName());
        } else {
            setError(result.error);
        }
        emit conversionChanged();
    });
    watch->setFuture(QtConcurrent::run(saveImageCopy, url.toLocalFile(), format.toLatin1()));
    return true;
}

QList<QUrl> FileShelf::currentFiles(const QList<QUrl> &urls)
{
    // Only the shelf's current local references may be revealed, shared or copied.
    refresh();
    QList<QUrl> current;
    for (const auto &url : urls) {
        if (current.contains(url)) continue;
        const auto matches = [&url](const QVariant &entry) { return entry.toMap().value("url").toUrl() == url; };
        if (!std::any_of(m_entries.cbegin(), m_entries.cend(), matches) || !QFileInfo::exists(url.toLocalFile())) {
            setError(tr("This file is no longer on the shelf or at its original location."));
            return {};
        }
        current.append(url);
    }
    setError(current.isEmpty() ? tr("Select a file from the shelf.") : QString{});
    return current;
}

bool FileShelf::copyPaths(const QList<QUrl> &urls)
{
    QStringList paths;
    for (const auto &url : currentFiles(urls)) paths.append(url.toLocalFile());
    if (paths.isEmpty() || !QGuiApplication::clipboard()) return false;
    QGuiApplication::clipboard()->setText(paths.join('\n'));
    return true;
}

bool FileShelf::reveal(const QList<QUrl> &urls)
{
    const auto files = currentFiles(urls);
    if (files.isEmpty()) return false;
    QStringList encoded;
    for (const auto &url : files) encoded.append(url.toString(QUrl::FullyEncoded));
    auto message = QDBusMessage::createMethodCall("org.freedesktop.FileManager1", "/org/freedesktop/FileManager1",
                                                 "org.freedesktop.FileManager1", "ShowItems");
    message.setArguments({encoded, QString{}});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, 4000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch, files] {
        if (watch->reply().type() == QDBusMessage::ErrorMessage) {
            const auto directory = QFileInfo(files.first().toLocalFile()).absolutePath();
            if (!QDesktopServices::openUrl(QUrl::fromLocalFile(directory))) setError(tr("Could not open the containing folder."));
        }
        watch->deleteLater();
    });
    return true;
}

bool FileShelf::share(const QList<QUrl> &urls)
{
    const auto files = currentFiles(urls);
    if (files.isEmpty()) return false;
    QStringList arguments;
    for (const auto &url : files) arguments.append(url.toString(QUrl::FullyEncoded));
    if (canShare() && QProcess::startDetached(m_shareHelper, arguments)) return true;
    setError(tr("KDE Connect is unavailable."));
    return false;
}

void FileShelf::dragFile(const QUrl &url, QObject *source)
{
    dragFiles({url}, source);
}

void FileShelf::dragFiles(const QList<QUrl> &urls, QObject *source)
{
    auto *item = qobject_cast<QQuickItem *>(source);
    if (!item || !item->window()) return;
    const auto files = currentFiles(urls);
    if (files.isEmpty()) return;
    const auto path = files.first().toLocalFile();
    auto *drag = new QDrag(item->window());
    auto *mime = new QMimeData;
    mime->setUrls(files);
    mime->setData("application/x-dev-island-shelf", "1");
    drag->setMimeData(mime);
    auto icon = QIcon::fromTheme(QMimeDatabase().mimeTypeForFile(path, QMimeDatabase::MatchExtension).iconName(),
                                 QIcon::fromTheme("text-x-generic"));
    drag->setPixmap(icon.pixmap(32, 32));
    drag->exec(Qt::CopyAction, Qt::CopyAction);
}
