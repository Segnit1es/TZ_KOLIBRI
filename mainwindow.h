#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QThread>
#include <QTimer>
#include "worker.h"

class QLineEdit;
class QPushButton;
class QCheckBox;
class QComboBox;
class QTextEdit;
class QProgressBar;
class QLabel;
class QSpinBox;

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private:
    Ui::MainWindow *ui;

    Settings collectSettings(bool* ok, QString* error) const;
    static bool parseKeyHex16(const QString& hex, quint64* outKey, QString* error);

    QLineEdit* m_inputDir = nullptr;
    QLineEdit* m_masks = nullptr;
    QCheckBox* m_deleteInput = nullptr;
    QLineEdit* m_outputDir = nullptr;
    QComboBox* m_collision = nullptr;

    QComboBox* m_mode = nullptr;      // once / timer
    QSpinBox* m_pollMs = nullptr;     // period

    QLineEdit* m_keyHex = nullptr;

    QPushButton* m_start = nullptr;
    QPushButton* m_stop = nullptr;

    QLabel* m_status = nullptr;
    QProgressBar* m_progress = nullptr;
    QTextEdit* m_log = nullptr;

    // threading
    QThread m_thread;
    Worker* m_worker = nullptr;
    QTimer m_timer;

    bool m_isRunningBatch = false;
private slots:
    void onBrowseInput();
    void onBrowseOutput();
    void onStart();
    void onStop();
    void onTimerTick();

    void onLog(const QString& msg);
    void onFileStarted(const QString& fileName, qint64 total);
    void onFileProgress(const QString& fileName, qint64 processed, qint64 total);
    void onFileFinished(const QString& fileName, bool ok, const QString& message);
    void onBatchFinished();

};
#endif // MAINWINDOW_H
