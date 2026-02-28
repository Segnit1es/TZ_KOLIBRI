#include "worker.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFile>
#include <QSaveFile>
#include <QDateTime>

Worker::Worker(QObject* parent) : QObject(parent) {}

static constexpr qint64 CHUNK = 1 * 1024 * 1024;

void Worker::cancel(){
    m_cancel.storeRelease(1);
}

static void xorBuffer(char* data, quint64 len, quint64 key, quint64 offsetBytes){
    for(quint64 i=0; i<len; ++i){
        int keyIndex = int((offsetBytes + quint64(i)) & 7ULL);
        quint8 keyByte = quint8((key >> (8 * keyIndex)) & 0xFF);
        data[i] = char(quint8(data[i]) ^ keyByte);
    }
}

bool Worker::parseMasks(const QStringList& masks, QStringList& outMasks, QString& error){
    outMasks.clear();
    for (const QString& raw : masks){
        QString m = raw.trimmed();
        if (m.isEmpty()) continue;
        outMasks.push_back(m);
    }
    if (outMasks.isEmpty()){
        error = "Не задана маска входных файлов.";
        return false;
    }
    return true;
}

QString Worker::makeOutputPath(const Settings& s, const QString& inputPath) const{
    QFileInfo inInfo(inputPath);
    QDir outDir(s.outputDir);
    QString baseName = inInfo.fileName();
    QString outPath = outDir.filePath(baseName);

    if (s.collision == Settings::NameCollision::Overwrite) return outPath;

    if (!QFileInfo::exists((outPath))) return outPath;

    QString stem = inInfo.completeBaseName();
    QString suffix = inInfo.suffix();
    QString dotSuffix = suffix.isEmpty()? QString() : QString(".") + suffix;
    for (int i =1; i<100000; ++i){
        QString candidate = outDir.filePath("%1_%2%3")
            .arg(stem)
            .arg(i,4,10,QChar('0'))
            .arg(dotSuffix);
        if (!QFileInfo::exists(candidate)) return candidate;
    }
    return outDir.filePath(QString("%1_%2%3"))
        .arg(stem)
        .arg(QDateTime::currentDateTimeUtc().toString("yyyyMMdd_hhmmss_zzz"))
        .arg(dotSuffix);
}

bool Worker::processFile(const Settings& s, const QString& inputPath){
    QFileInfo inInfo(inputPath);
    if (!inInfo.exists() || !inInfo.isFile()) return false;

    const quint64 total = inInfo.size();
    emit fileStarted(inInfo.fileName(), total);

    QFile in(inputPath);
    if (!in.open(QIODevice::ReadOnly)){
        emit fileFinished(inInfo.fileName(), false, "Не удалось открыть входной файл.");
        return false;
    }

    QDir outDir(s.outputDir);
    if (!outDir.exists()) outDir.mkpath(".");

    const QString outPath = makeOutputPath(s, inputPath);

    QSaveFile out(outPath);
    out.setDirectWriteFallback(true);
    if (!out.open(QIODevice::WriteOnly)){
        emit fileFinished(inInfo.fileName(), false, "Не удалось открыть выходной файл на запись.");
        return false;
    }

    quint64 processed = 0;
    QByteArray buf;
    buf.resize(int(CHUNK));

    while (!in.atEnd()){
        if (m_cancel.loadAcquire() != 0){
            out.cancelWriting();
            emit fileFinished(inInfo.fileName(), false,"Отменено пользователем.");
            return false;
        }

        quint64 n = in.read(buf.data(),buf.size());
        if (n<0){
            out.cancelWriting();
            emit fileFinished(inInfo.fileName(), false, "Ошибка чтения входного файла.");
            return false;
        }
        if (n==0) break;

        xorBuffer(buf.data(), n, s.xorKey, quint64(processed));

        quint64 wn = out.write(buf.constData(), n);
        if (wn != n){
            out.cancelWriting();
            emit fileFinished(inInfo.fileName(), false, "Ошибка записи выходного файла.");
            return false;
        }
        processed += n;
        emit fileProgress(inInfo.fileName(), processed, total);
    }

    if (!out.commit()){
        emit fileFinished(inInfo.fileName(), false,"Не удалось завершить запись.");
        return false;
    }
    in.close();

    if (s.deleteInput){
        QFile::remove(inputPath);
    }

    emit fileFinished(inInfo.fileName(), true, QString("Готово: %1").arg(QFileInfo(outPath).fileName()));
    return true;
}

void Worker::processOnce(Settings s){
    m_cancel.storeRelease(0);

    QStringList masks;
    QString err;

    if (!parseMasks(s.masks, masks, err)){
        emit log(err);
        emit batchFinished();
        return;
    }

    QDir inputDir(s.inputDir);
    if (!inputDir.exists()){
        emit log("Входная директория не существует.");
        emit batchFinished();
        return;
    }
    if (s.outputDir.trimmed().isEmpty()){
        emit log("Не задан путь сохранения результирующих файлов.");
        emit batchFinished();
        return;
    }

    emit log(QString("Поиск файлов в: %1").arg(QDir::toNativeSeparators(s.inputDir)));
    emit log(QString("Маски: %1").arg(masks.join("; ")));
    emit log(QString("Выход: %1").arg(QDir::toNativeSeparators(s.outputDir)));

    QStringList found;
    for (const QString& m : masks){
        QDirIterator it(s.inputDir, QStringList{m}, QDir::Files | QDir::NoSymLinks, QDirIterator::NoIteratorFlags);
        while (it.hasNext())
            found.push_back(it.next());
    }
    found.removeDuplicates();

    if (found.isEmpty()){
        emit log("Файлы по заданным маскам не найдены.");
        emit batchFinished();
        return;
    }

    emit log(QString("Найдено файлов: %1").arg(found.size()));

    int okCount = 0;
    for (const QString& path : found){
        if (m_cancel.loadAcquire() != 0) break;
        if (processFile(s,path)) okCount++;
    }
    emit log(QString("Завершено. Успешно обработано: %1 из %2").arg(okCount).arg(found.size()));
    emit batchFinished();
}
