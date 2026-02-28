#ifndef WORKER_H
#define WORKER_H

#include <QObject>
#include <QString>
#include <QStringList>
#include <QAtomicInt>

struct Settings{
    QString inputDir;
    QStringList masks;
    bool deleteInput = false;
    QString outputDir;
    quint64 xorKey = 0;
    enum class NameCollision { Overwrite, AddCounter } collision = NameCollision::AddCounter;
};


class Worker : public QObject
{
    Q_OBJECT
public:
    explicit Worker(QObject* parent = nullptr);
public slots:
    void processOnce(Settings s);
    void cancel();
signals:
    void log(QString msg);
    void fileStarted(QString fileName, quint64 totalBytes);
    void fileProgress(QString fileName, quint64 processedBytes, quint64 totalBytes);
    void fileFinished(QString fileName, bool ok, QString message);
    void batchFinished();
private:
    bool processFile(const Settings& s, const QString& inputPath);
    QString makeOutputPath(const Settings& s, const QString& inputPath) const;
    static bool parseMasks(const QStringList& masks, QStringList& outMasks, QString& error);
    QAtomicInt m_cancel{0};
};

#endif // WORKER_H
