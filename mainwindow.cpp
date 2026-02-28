#include "mainwindow.h"
#include "ui_MainWindow.h"

#include <QFileDialog>
#include <QMessageBox>
#include <QDateTime>
#include <QMetaType>

static QString ts()
{
    return QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss");
}

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);

    qRegisterMetaType<Settings>("Settings");

    connect(ui->m_inputDirSearch, &QPushButton::clicked, this, &MainWindow::onBrowseInput);
    connect(ui->m_outputDirSearch, &QPushButton::clicked, this, &MainWindow::onBrowseOutput);

    connect(ui->m_start, &QPushButton::clicked, this, &MainWindow::onStart);
    connect(ui->m_stop, &QPushButton::clicked, this, &MainWindow::onStop);

    ui->m_stop->setEnabled(false);

    for (int i = 0; i < ui->m_mode->count(); ++i)
        ui->m_mode->setItemData(i, i);

    for (int i = 0; i < ui->m_collision->count(); ++i)
        ui->m_collision->setItemData(i, i);

    m_worker = new Worker();
    m_worker->moveToThread(&m_thread);

    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);

    connect(m_worker, &Worker::log, this, &MainWindow::onLog);
    connect(m_worker, &Worker::fileStarted, this, &MainWindow::onFileStarted);
    connect(m_worker, &Worker::fileProgress, this, &MainWindow::onFileProgress);
    connect(m_worker, &Worker::fileFinished, this, &MainWindow::onFileFinished);
    connect(m_worker, &Worker::batchFinished, this, &MainWindow::onBatchFinished);

    m_thread.start();

    m_timer.setSingleShot(false);
    connect(&m_timer, &QTimer::timeout, this, &MainWindow::onTimerTick);
}

MainWindow::~MainWindow(){
    m_timer.stop();

    if (m_worker)
        QMetaObject::invokeMethod(m_worker, "cancel", Qt::QueuedConnection);

    m_thread.quit();
    m_thread.wait(2000);

    delete ui;
}

void MainWindow::onBrowseInput(){
    const QString dir = QFileDialog::getExistingDirectory(this, "Выберите входную папку");
    if (!dir.isEmpty() && ui->m_inputDir)
        ui->m_inputDir->setText(dir);
}

void MainWindow::onBrowseOutput(){
    const QString dir = QFileDialog::getExistingDirectory(this, "Выберите выходную папку");
    if (!dir.isEmpty() && ui->m_outputDir)
        ui->m_outputDir->setText(dir);
}

bool MainWindow::parseKeyHex16(const QString& hex, quint64* outKey, QString* error){
    QString h = hex.trimmed();
    if (h.startsWith("0x") || h.startsWith("0X"))
        h = h.mid(2);

    if (h.size() != 16){
        if (error) *error = "Ключ должен быть ровно 16 hex-символов (8 байт).";
        return false;
    }

    bool ok = false;
    const quint64 v = h.toULongLong(&ok, 16);
    if (!ok){
        if (error) *error = "Ключ содержит недопустимые hex-символы.";
        return false;
    }

    if (outKey) *outKey = v;
    return true;
}

Settings MainWindow::collectSettings(bool* ok, QString* error) const{
    Settings s;

    s.inputDir = ui->m_inputDir ? ui->m_inputDir->text().trimmed() : QString();

    const QString masksRaw = ui->m_masks ? ui->m_masks->text() : QString();
    QString normalized = masksRaw;
    normalized.replace(",", ";");
    QStringList parts = normalized.split(";", Qt::SkipEmptyParts);
    for (QString& p : parts) p = p.trimmed();
    s.masks = parts;

    s.deleteInput = ui->m_deleteInput ? ui->m_deleteInput->isChecked() : false;
    s.outputDir = ui->m_outputDir ? ui->m_outputDir->text().trimmed() : QString();

    if (ui->m_collision)
        s.collision = Settings::NameCollision(ui->m_collision->currentData().toInt());

    QString keyErr;
    quint64 key = 0;
    const QString keyText = ui->m_keyHex ? ui->m_keyHex->text() : QString();
    if (!parseKeyHex16(keyText, &key, &keyErr)){
        if (ok) *ok = false;
        if (error) *error = keyErr;
        return s;
    }
    s.xorKey = key;

    if (s.inputDir.isEmpty()){
        if (ok) *ok = false;
        if (error) *error = "Не задана входная папка.";
        return s;
    }
    if (s.outputDir.isEmpty()){
        if (ok) *ok = false;
        if (error) *error = "Не задана выходная папка.";
        return s;
    }
    if (s.masks.isEmpty()){
        if (ok) *ok = false;
        if (error) *error = "Не задана маска файлов.";
        return s;
    }

    if (ok) *ok = true;
    return s;
}

void MainWindow::onStart(){
    if (m_isRunningBatch)
        return;

    bool ok = false;
    QString err;
    Settings s = collectSettings(&ok, &err);
    if (!ok){
        QMessageBox::warning(this, "Ошибка настроек", err);
        return;
    }

    if (ui->m_progress) ui->m_progress->setValue(0);
    if (ui->m_status) ui->m_status->setText("Запуск...");

    if (ui->m_start) ui->m_start->setEnabled(false);
    if (ui->m_stop) ui->m_stop->setEnabled(true);

    const bool timerMode = (ui->m_mode && ui->m_mode->currentData().toInt() == 1);
    if (timerMode){
        onLog("Режим: по таймеру. Ожидание файлов...");
        const int periodMs = ui->m_pollMs ? ui->m_pollMs->value() : 2000;
        m_timer.start(periodMs);
        onTimerTick();
    }
    else{
        onLog("Режим: разовый запуск.");
        m_isRunningBatch = true;
        QMetaObject::invokeMethod(m_worker, "processOnce", Qt::QueuedConnection, Q_ARG(Settings, s));
    }
}

void MainWindow::onStop(){
    m_timer.stop();

    if (m_worker)
        m_worker->cancel();

    if (ui->m_status) ui->m_status->setText("Остановка...");
    if (ui->m_start) ui->m_start->setEnabled(true);
    if (ui->m_stop) ui->m_stop->setEnabled(false);
}

void MainWindow::onTimerTick(){
    if (m_isRunningBatch)
        return;

    bool ok = false;
    QString err;
    Settings s = collectSettings(&ok, &err);
    if (!ok){
        onLog(QString("Ошибка настроек: %1").arg(err));
        return;
    }

    m_isRunningBatch = true;
    QMetaObject::invokeMethod(m_worker, "processOnce", Qt::QueuedConnection, Q_ARG(Settings, s));
}

void MainWindow::onLog(const QString& msg){
    if (!ui->m_log) return;
    ui->m_log->append(QString("[%1] %2").arg(ts(), msg));
}

void MainWindow::onFileStarted(const QString& fileName, qint64 total){
    if (ui->m_status)
        ui->m_status->setText(QString("Обработка: %1 (%2 байт)").arg(fileName).arg(total));
    if (ui->m_progress)
        ui->m_progress->setValue(0);
}

void MainWindow::onFileProgress(const QString& fileName, qint64 processed, qint64 total){
    if (ui->m_progress && total > 0){
        int p = int((double(processed) / double(total)) * 100.0);
        if (p < 0) p = 0;
        if (p > 100) p = 100;
        ui->m_progress->setValue(p);
    }

    if (ui->m_status){
        ui->m_status->setText(QString("Обработка: %1 (%2 / %3 байт)")
                                  .arg(fileName).arg(processed).arg(total));
    }
}

void MainWindow::onFileFinished(const QString& fileName, bool ok, const QString& message){
    onLog(QString("%1: %2").arg(fileName, message));

    if (!ui->m_status) return;

    if (!ok)
        ui->m_status->setText(QString("Ошибка: %1").arg(fileName));
    else
        ui->m_status->setText(QString("Готово: %1").arg(fileName));
}

void MainWindow::onBatchFinished(){
    m_isRunningBatch = false;

    if (ui->m_progress)
        ui->m_progress->setValue(0);

    const bool timerMode = (ui->m_mode && ui->m_mode->currentData().toInt() == 1);
    if (!timerMode){
        if (ui->m_status) ui->m_status->setText("Готово.");
        if (ui->m_start) ui->m_start->setEnabled(true);
        if (ui->m_stop) ui->m_stop->setEnabled(false);
    }
    else{
        if (ui->m_status) ui->m_status->setText("Ожидание (таймер)...");
    }
}
