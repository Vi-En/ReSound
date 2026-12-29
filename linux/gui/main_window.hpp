#pragma once

#include "resound/engine.hpp"
#include "resound/pairing.hpp"

#include <QElapsedTimer>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QVBoxLayout>

#include <memory>

class AudioMeterWidget;
class LatencyGraphWidget;
class QrWidget;
class SegmentedControl;
class SidebarNav;
class SmoothStack;
class StatusOrbWidget;
class ToggleSwitch;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void onFrameTick();
    void onStatsTick();
    void onToggleStartStop();
    void onRoleChanged(int index);
    void onNavChanged(int index);
    void onRotateKey();
    void onCopyPairingUri();
    void onSetupUsbAdb();
    void onScanLanServers();
    void onServerSelected(QListWidgetItem* item);
    void onBitrateChanged(int value);
    void onSpeakerVolumeChanged(int value);
    void onMicVolumeChanged(int value);
    void onMuteToggled(bool checked);
    void onMicMuteToggled(bool checked);
    void onRnnoiseToggled(bool checked);

private:
    void setupUi();
    void applyTheme();
    void setupTrayIcon();
    void updatePairingDisplay();
    void startServer();
    void startClient();
    void stopEngine();
    void setPrimaryActionButton(bool running);
    resound::AudioConfig readAudioConfig() const;

    QFrame* createCard(const QString& title = {});
    QWidget* createSettingRow(const QString& label, const QString& hint, QWidget* control, bool bottomLine);

    QWidget* buildOverviewPage();
    QWidget* buildPairingPage();
    QWidget* buildAudioPage();
    QWidget* buildNetworkPage();

    std::shared_ptr<resound::AudioBackend> backend_;
    resound::ReSoundEngine engine_;
    resound::PairingKey pairingKey_;
    bool quitting_ = false;
    bool usingTcpClient_ = false;
    int streamModeIdx_ = 0;
    int captureIdx_ = 0;
    int codecIdx_ = 0;
    int frameMsIdx_ = 1;
    int latencyIdx_ = 1;

    // 60 fps animation scheduler
    QTimer* animTimer_ = nullptr;
    QTimer* statsTimer_ = nullptr;
    QElapsedTimer frameClock_;

    // Toolbar
    SegmentedControl* roleSegment_ = nullptr;
    QPushButton* startStopBtn_ = nullptr;

    // Navigation & pages
    SidebarNav* sidebar_ = nullptr;
    SmoothStack* pages_ = nullptr;

    // Overview
    StatusOrbWidget* statusOrb_ = nullptr;
    QLabel* statusHeadline_ = nullptr;
    QLabel* statusDetail_ = nullptr;
    QLabel* sasPill_ = nullptr;
    AudioMeterWidget* audioMeters_ = nullptr;
    LatencyGraphWidget* latencyGraph_ = nullptr;
    QSlider* spkVolSlider_ = nullptr;
    QLabel* spkVolLabel_ = nullptr;
    QPushButton* spkMuteBtn_ = nullptr;
    QSlider* micVolSlider_ = nullptr;
    QLabel* micVolLabel_ = nullptr;
    QPushButton* micMuteBtn_ = nullptr;
    QWidget* peersContainer_ = nullptr;
    QVBoxLayout* peersLayout_ = nullptr;
    QLabel* noPeersLabel_ = nullptr;

    // Pairing
    QrWidget* qrWidget_ = nullptr;
    QLineEdit* uriEdit_ = nullptr;
    QLabel* keyFpLabel_ = nullptr;
    QLabel* pairingHint_ = nullptr;

    // Audio
    SegmentedControl* modeSegment_ = nullptr;
    SegmentedControl* captureSegment_ = nullptr;
    SegmentedControl* codecSegment_ = nullptr;
    SegmentedControl* frameSegment_ = nullptr;
    SegmentedControl* latencySegment_ = nullptr;
    QSlider* bitrateSlider_ = nullptr;
    QLabel* bitrateValueLabel_ = nullptr;
    ToggleSwitch* rnnoiseToggle_ = nullptr;

    // Network
    QLabel* localIpValue_ = nullptr;
    QLabel* blockedCountValue_ = nullptr;
    QSpinBox* portSpin_ = nullptr;
    QListWidget* discoveredList_ = nullptr;
    QLineEdit* clientUriEdit_ = nullptr;
    QLineEdit* clientHostEdit_ = nullptr;
    QSpinBox* clientPortSpin_ = nullptr;
    QLineEdit* clientKeyEdit_ = nullptr;
    SegmentedControl* clientTransportSegment_ = nullptr;

    // Tray
    QSystemTrayIcon* tray_ = nullptr;
    QAction* trayToggleAction_ = nullptr;
};
