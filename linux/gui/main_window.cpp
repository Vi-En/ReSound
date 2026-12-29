#include "main_window.hpp"

#include "audio_meter_widget.hpp"
#include "latency_graph_widget.hpp"
#include "qr_widget.hpp"
#include "segmented_control.hpp"
#include "sidebar_nav.hpp"
#include "smooth_stack.hpp"
#include "status_orb_widget.hpp"
#include "toggle_switch.hpp"

#include "resound/denoiser.hpp"
#include "resound/lan_guard.hpp"
#include "resound/transport.hpp"
#include "linux_audio_factory.hpp"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QScrollArea>
#include <QStyle>

#include <algorithm>

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent),
      backend_(resound::create_linux_audio_backend("auto")),
      engine_(backend_),
      pairingKey_(resound::load_or_create_pairing_key()) {
    setWindowTitle("ReSound");
    resize(980, 680);
    setMinimumSize(860, 600);

    applyTheme();
    setupUi();
    setupTrayIcon();
    updatePairingDisplay();

    // Unified 60 fps animation timer
    frameClock_.start();
    animTimer_ = new QTimer(this);
    animTimer_->setTimerType(Qt::PreciseTimer);
    animTimer_->setInterval(16);
    connect(animTimer_, &QTimer::timeout, this, &MainWindow::onFrameTick);
    animTimer_->start();

    // Slower telemetry polling timer (keeps CPU usage minimal)
    statsTimer_ = new QTimer(this);
    statsTimer_->setInterval(140);
    connect(statsTimer_, &QTimer::timeout, this, &MainWindow::onStatsTick);
    statsTimer_->start();
}

MainWindow::~MainWindow() {
    engine_.stop();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!quitting_ && tray_ && tray_->isVisible()) {
        hide();
        event->ignore();
        return;
    }
    engine_.stop();
    event->accept();
}

void MainWindow::applyTheme() {
    setStyleSheet(R"(
        QMainWindow, QWidget#Central, QWidget#Page {
            background-color: #161618;
        }
        QWidget {
            color: #F5F5F7;
            font-family: "Inter", "SF Pro Text", "Noto Sans", "DejaVu Sans", sans-serif;
            font-size: 13px;
        }
        QFrame#Toolbar {
            background-color: #1C1C1E;
            border-bottom: 1px solid rgba(255, 255, 255, 0.08);
        }
        QFrame#Card {
            background-color: #222225;
            border: 1px solid rgba(255, 255, 255, 0.07);
            border-radius: 12px;
        }
        QFrame#Hairline {
            background-color: rgba(255, 255, 255, 0.07);
            max-height: 1px;
            min-height: 1px;
        }
        QFrame#PeerRow {
            background-color: #2C2C2E;
            border-radius: 8px;
        }
        QLabel {
            background: transparent;
        }
        QLabel#SectionTitle {
            font-size: 11px;
            font-weight: 600;
            color: #8E8E93;
            letter-spacing: 0.4px;
        }
        QLabel#PageTitle {
            font-size: 20px;
            font-weight: 600;
            color: #F5F5F7;
        }
        QLabel#HeroTitle {
            font-size: 16px;
            font-weight: 600;
            color: #F5F5F7;
        }
        QLabel#Muted {
            color: #98989D;
            font-size: 12px;
        }
        QLabel#Caption {
            color: #636366;
            font-size: 11px;
        }
        QLabel#MonoValue {
            font-family: "JetBrains Mono", "SF Mono", "DejaVu Sans Mono", monospace;
            font-size: 12px;
            color: #F5F5F7;
        }
        QLabel#LanPill {
            background-color: #1A3322;
            border: 1px solid #2A5B3A;
            border-radius: 6px;
            padding: 3px 9px;
            color: #30D158;
            font-size: 11px;
            font-weight: 600;
        }
        QLabel#SasPill {
            background-color: #2C2C2E;
            border: 1px solid #3E3E42;
            border-radius: 8px;
            padding: 5px 10px;
            color: #F5F5F7;
            font-family: "JetBrains Mono", "SF Mono", "DejaVu Sans Mono", monospace;
            font-size: 12px;
            font-weight: 600;
        }
        QLineEdit, QSpinBox, QListWidget {
            background-color: #161618;
            border: 1px solid #333336;
            border-radius: 8px;
            padding: 5px 10px;
            color: #F5F5F7;
            selection-background-color: #0A84FF;
        }
        QLineEdit:focus, QSpinBox:focus {
            border-color: #0A84FF;
        }
        QSpinBox::up-button, QSpinBox::down-button {
            background: transparent;
            border: none;
            width: 18px;
        }
        QListWidget::item {
            padding: 7px 10px;
            border-radius: 6px;
        }
        QListWidget::item:selected {
            background-color: #0A84FF;
            color: #FFFFFF;
        }
        QPushButton {
            background-color: #2C2C2E;
            border: 1px solid #3A3A3D;
            border-radius: 8px;
            padding: 6px 14px;
            color: #F5F5F7;
            font-weight: 500;
        }
        QPushButton:hover {
            background-color: #363639;
        }
        QPushButton:pressed {
            background-color: #3A3A3D;
        }
        QPushButton#PrimaryBtn {
            background-color: #0A84FF;
            border: 1px solid #2B95FF;
            color: #FFFFFF;
            padding: 6px 16px;
            font-weight: 600;
        }
        QPushButton#PrimaryBtn:hover {
            background-color: #2190FF;
        }
        QPushButton#StopBtn {
            background-color: #FF453A;
            border: 1px solid #FF645B;
            color: #FFFFFF;
            padding: 6px 16px;
            font-weight: 600;
        }
        QPushButton#StopBtn:hover {
            background-color: #FF5B52;
        }
        QPushButton#MuteBtn {
            padding: 4px 10px;
            font-size: 11px;
            min-width: 52px;
        }
        QPushButton#MuteBtn:checked {
            background-color: #4A2322;
            border-color: #FF453A;
            color: #FF453A;
        }
        QPushButton#DangerGhost {
            background-color: transparent;
            border: 1px solid rgba(255, 69, 58, 0.45);
            color: #FF453A;
            padding: 3px 10px;
            font-size: 11px;
        }
        QPushButton#DangerGhost:hover {
            background-color: rgba(255, 69, 58, 0.16);
        }
        QSlider::groove:horizontal {
            height: 4px;
            background: #3A3A3D;
            border-radius: 2px;
        }
        QSlider::sub-page:horizontal {
            background: #0A84FF;
            border-radius: 2px;
        }
        QSlider::handle:horizontal {
            background: #F5F5F7;
            width: 14px;
            height: 14px;
            margin: -5px 0;
            border-radius: 7px;
        }
        QScrollArea {
            background-color: #161618;
            border: none;
        }
        QScrollBar:vertical {
            background: transparent;
            width: 8px;
            margin: 4px 2px 4px 0;
        }
        QScrollBar::handle:vertical {
            background: #3A3A3D;
            border-radius: 4px;
            min-height: 28px;
        }
        QScrollBar::handle:vertical:hover {
            background: #525256;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
            background: none;
            height: 0;
        }
    )");
}

QFrame* MainWindow::createCard(const QString& title) {
    auto* frame = new QFrame(this);
    frame->setObjectName("Card");
    auto* lay = new QVBoxLayout(frame);
    lay->setContentsMargins(16, 12, 16, 12);
    lay->setSpacing(8);
    if (!title.isEmpty()) {
        auto* lbl = new QLabel(title.toUpper(), frame);
        lbl->setObjectName("SectionTitle");
        lay->addWidget(lbl);
    }
    return frame;
}

QWidget* MainWindow::createSettingRow(const QString& label, const QString& hint,
                                      QWidget* control, bool bottomLine) {
    auto* wrap = new QWidget(this);
    auto* vlay = new QVBoxLayout(wrap);
    vlay->setContentsMargins(0, 0, 0, 0);
    vlay->setSpacing(0);

    auto* row = new QHBoxLayout();
    row->setContentsMargins(0, 8, 0, 8);
    row->setSpacing(12);

    auto* textCol = new QVBoxLayout();
    textCol->setSpacing(2);
    auto* lbl = new QLabel(label, wrap);
    lbl->setStyleSheet("font-weight: 500; color: #F5F5F7;");
    textCol->addWidget(lbl);
    if (!hint.isEmpty()) {
        auto* h = new QLabel(hint, wrap);
        h->setObjectName("Caption");
        textCol->addWidget(h);
    }
    row->addLayout(textCol, 1);
    row->addWidget(control, 0, Qt::AlignRight | Qt::AlignVCenter);
    vlay->addLayout(row);

    if (bottomLine) {
        auto* line = new QFrame(wrap);
        line->setObjectName("Hairline");
        vlay->addWidget(line);
    }
    return wrap;
}

void MainWindow::setupUi() {
    auto* central = new QWidget(this);
    central->setObjectName("Central");
    setCentralWidget(central);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Unified 52px toolbar
    auto* toolbar = new QFrame(this);
    toolbar->setObjectName("Toolbar");
    toolbar->setFixedHeight(52);
    auto* tb = new QHBoxLayout(toolbar);
    tb->setContentsMargins(18, 0, 18, 0);
    tb->setSpacing(10);

    auto* brand = new QLabel("ReSound", toolbar);
    brand->setStyleSheet("font-size: 15px; font-weight: 600; color: #F5F5F7;");
    tb->addWidget(brand, 0, Qt::AlignVCenter);

    tb->addSpacing(8);
    roleSegment_ = new SegmentedControl({"Host", "Receiver"}, toolbar);
    roleSegment_->setFixedWidth(168);
    connect(roleSegment_, &SegmentedControl::currentIndexChanged, this, &MainWindow::onRoleChanged);
    tb->addWidget(roleSegment_, 0, Qt::AlignVCenter);

    tb->addStretch(1);

    auto* lanPill = new QLabel("LAN Only", toolbar);
    lanPill->setObjectName("LanPill");
    lanPill->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    lanPill->setToolTip("Traffic is restricted to RFC 1918, link-local, and loopback addresses (TTL=1, no DNS).");
    tb->addWidget(lanPill, 0, Qt::AlignVCenter);

    startStopBtn_ = new QPushButton("Start", toolbar);
    startStopBtn_->setObjectName("PrimaryBtn");
    startStopBtn_->setFixedSize(84, 30);
    connect(startStopBtn_, &QPushButton::clicked, this, &MainWindow::onToggleStartStop);
    tb->addWidget(startStopBtn_, 0, Qt::AlignVCenter);
    root->addWidget(toolbar);

    // Master-detail body
    auto* body = new QHBoxLayout();
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    sidebar_ = new SidebarNav(this);
    connect(sidebar_, &SidebarNav::currentIndexChanged, this, &MainWindow::onNavChanged);
    body->addWidget(sidebar_);

    pages_ = new SmoothStack(this);
    pages_->addWidget(buildOverviewPage());
    pages_->addWidget(buildPairingPage());
    pages_->addWidget(buildAudioPage());
    pages_->addWidget(buildNetworkPage());
    body->addWidget(pages_, 1);
}

QWidget* MainWindow::buildOverviewPage() {
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    auto* page = new QWidget(scroll);
    page->setObjectName("Page");
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(24, 16, 24, 16);
    lay->setSpacing(12);

    // Hero status card
    auto* hero = createCard();
    auto* hrow = new QHBoxLayout();
    hrow->setSpacing(14);
    statusOrb_ = new StatusOrbWidget(hero);
    hrow->addWidget(statusOrb_);

    auto* textCol = new QVBoxLayout();
    textCol->setSpacing(2);
    statusHeadline_ = new QLabel("Ready to stream", hero);
    statusHeadline_->setObjectName("HeroTitle");
    statusDetail_ = new QLabel("Local network only • X25519 + XChaCha20-Poly1305", hero);
    statusDetail_->setObjectName("Muted");
    textCol->addWidget(statusHeadline_);
    textCol->addWidget(statusDetail_);
    hrow->addLayout(textCol, 1);

    sasPill_ = new QLabel("SAS —", hero);
    sasPill_->setObjectName("SasPill");
    hrow->addWidget(sasPill_);
    static_cast<QVBoxLayout*>(hero->layout())->addLayout(hrow);
    lay->addWidget(hero);

    // Audio levels + compact gain controls
    auto* meterCard = createCard("Audio Levels");
    audioMeters_ = new AudioMeterWidget(meterCard);
    static_cast<QVBoxLayout*>(meterCard->layout())->addWidget(audioMeters_);

    auto* line = new QFrame(meterCard);
    line->setObjectName("Hairline");
    static_cast<QVBoxLayout*>(meterCard->layout())->addWidget(line);

    auto* gainRow = new QHBoxLayout();
    gainRow->setSpacing(18);

    auto buildGainGroup = [&](const QString& label, int maxVal, QSlider*& slider,
                              QLabel*& valLbl, QPushButton*& muteBtn) {
        auto* g = new QHBoxLayout();
        g->setSpacing(8);
        auto* name = new QLabel(label, meterCard);
        name->setObjectName("Muted");
        name->setMinimumWidth(52);
        slider = new QSlider(Qt::Horizontal, meterCard);
        slider->setRange(0, maxVal);
        slider->setValue(100);
        valLbl = new QLabel("100%", meterCard);
        valLbl->setObjectName("MonoValue");
        valLbl->setMinimumWidth(38);
        muteBtn = new QPushButton("Mute", meterCard);
        muteBtn->setObjectName("MuteBtn");
        muteBtn->setCheckable(true);
        g->addWidget(name);
        g->addWidget(slider, 1);
        g->addWidget(valLbl);
        g->addWidget(muteBtn);
        return g;
    };

    gainRow->addLayout(buildGainGroup("Output", 150, spkVolSlider_, spkVolLabel_, spkMuteBtn_), 1);
    gainRow->addLayout(buildGainGroup("Mic", 200, micVolSlider_, micVolLabel_, micMuteBtn_), 1);
    connect(spkVolSlider_, &QSlider::valueChanged, this, &MainWindow::onSpeakerVolumeChanged);
    connect(micVolSlider_, &QSlider::valueChanged, this, &MainWindow::onMicVolumeChanged);
    connect(spkMuteBtn_, &QPushButton::toggled, this, &MainWindow::onMuteToggled);
    connect(micMuteBtn_, &QPushButton::toggled, this, &MainWindow::onMicMuteToggled);
    static_cast<QVBoxLayout*>(meterCard->layout())->addLayout(gainRow);
    lay->addWidget(meterCard);

    // Telemetry card
    auto* latCard = createCard("Latency & Throughput");
    latencyGraph_ = new LatencyGraphWidget(latCard);
    static_cast<QVBoxLayout*>(latCard->layout())->addWidget(latencyGraph_);
    lay->addWidget(latCard);

    // Connected devices card
    auto* peersCard = createCard("Connected Devices");
    peersContainer_ = new QWidget(peersCard);
    peersLayout_ = new QVBoxLayout(peersContainer_);
    peersLayout_->setContentsMargins(0, 0, 0, 0);
    peersLayout_->setSpacing(6);
    noPeersLabel_ = new QLabel("No devices connected.", peersContainer_);
    noPeersLabel_->setObjectName("Muted");
    peersLayout_->addWidget(noPeersLabel_);
    static_cast<QVBoxLayout*>(peersCard->layout())->addWidget(peersContainer_);
    lay->addWidget(peersCard);

    lay->addStretch(1);
    scroll->setWidget(page);
    return scroll;
}

QWidget* MainWindow::buildPairingPage() {
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    auto* page = new QWidget(scroll);
    page->setObjectName("Page");
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(24, 20, 24, 20);
    lay->setSpacing(14);

    auto* title = new QLabel("Pairing", page);
    title->setObjectName("PageTitle");
    lay->addWidget(title);

    auto* card = createCard();
    auto* row = new QHBoxLayout();
    row->setSpacing(24);
    qrWidget_ = new QrWidget(card);
    qrWidget_->setFixedSize(210, 210);
    row->addWidget(qrWidget_, 0, Qt::AlignTop);

    auto* col = new QVBoxLayout();
    col->setSpacing(12);
    auto* heading = new QLabel("Scan with ReSound for Android", card);
    heading->setObjectName("HeroTitle");
    col->addWidget(heading);

    keyFpLabel_ = new QLabel(card);
    keyFpLabel_->setObjectName("MonoValue");
    keyFpLabel_->setStyleSheet("color: #0A84FF;");
    col->addWidget(keyFpLabel_);

    uriEdit_ = new QLineEdit(card);
    uriEdit_->setReadOnly(true);
    col->addWidget(uriEdit_);

    auto* btns = new QHBoxLayout();
    btns->setSpacing(8);
    auto* copyBtn = new QPushButton("Copy URI", card);
    auto* rotBtn = new QPushButton("Rotate Key", card);
    auto* usbBtn = new QPushButton("USB Cable (ADB)", card);
    connect(copyBtn, &QPushButton::clicked, this, &MainWindow::onCopyPairingUri);
    connect(rotBtn, &QPushButton::clicked, this, &MainWindow::onRotateKey);
    connect(usbBtn, &QPushButton::clicked, this, &MainWindow::onSetupUsbAdb);
    btns->addWidget(copyBtn);
    btns->addWidget(rotBtn);
    btns->addWidget(usbBtn);
    btns->addStretch(1);
    col->addLayout(btns);

    pairingHint_ = new QLabel("Keys are stored locally with 0600 permissions and never leave your LAN.", card);
    pairingHint_->setObjectName("Muted");
    pairingHint_->setWordWrap(true);
    col->addWidget(pairingHint_);
    col->addStretch(1);

    row->addLayout(col, 1);
    static_cast<QVBoxLayout*>(card->layout())->addLayout(row);
    lay->addWidget(card);
    lay->addStretch(1);

    scroll->setWidget(page);
    return scroll;
}

QWidget* MainWindow::buildAudioPage() {
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    auto* page = new QWidget(scroll);
    page->setObjectName("Page");
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(24, 20, 24, 20);
    lay->setSpacing(14);

    auto* title = new QLabel("Audio", page);
    title->setObjectName("PageTitle");
    lay->addWidget(title);

    auto* routingCard = createCard("Routing");
    auto* rl = static_cast<QVBoxLayout*>(routingCard->layout());
    modeSegment_ = new SegmentedControl({"Duplex", "Speaker", "Mic"}, routingCard);
    modeSegment_->setFixedWidth(250);
    connect(modeSegment_, &SegmentedControl::currentIndexChanged, this, [this](int idx) { streamModeIdx_ = idx; });
    rl->addWidget(createSettingRow("Stream Mode", "Direction between host and connected device", modeSegment_, true));

    captureSegment_ = new SegmentedControl({"System Monitor", "Virtual Sink"}, routingCard);
    captureSegment_->setFixedWidth(250);
    connect(captureSegment_, &SegmentedControl::currentIndexChanged, this, [this](int idx) { captureIdx_ = idx; });
    rl->addWidget(createSettingRow("Capture Source", "Monitor default output or expose a dedicated sink", captureSegment_, false));
    lay->addWidget(routingCard);

    auto* qualityCard = createCard("Encoding & Buffer");
    auto* ql = static_cast<QVBoxLayout*>(qualityCard->layout());
    codecSegment_ = new SegmentedControl({"Opus", "PCM16", "Float32"}, qualityCard);
    codecSegment_->setFixedWidth(250);
    connect(codecSegment_, &SegmentedControl::currentIndexChanged, this, [this](int idx) { codecIdx_ = idx; });
    ql->addWidget(createSettingRow("Codec", "Opus low-delay or lossless raw PCM over LAN", codecSegment_, true));

    frameSegment_ = new SegmentedControl({"2.5 ms", "5 ms", "10 ms", "20 ms"}, qualityCard);
    frameSegment_->setCurrentIndex(1);
    frameSegment_->setFixedWidth(270);
    connect(frameSegment_, &SegmentedControl::currentIndexChanged, this, [this](int idx) { frameMsIdx_ = idx; });
    ql->addWidget(createSettingRow("Frame Size", "Smaller frames lower latency; larger frames reduce overhead", frameSegment_, true));

    latencySegment_ = new SegmentedControl({"Ultra", "Low", "Balanced", "Stable"}, qualityCard);
    latencySegment_->setCurrentIndex(1);
    latencySegment_->setFixedWidth(280);
    connect(latencySegment_, &SegmentedControl::currentIndexChanged, this, [this](int idx) { latencyIdx_ = idx; });
    ql->addWidget(createSettingRow("Jitter Buffer", "Adaptive playout depth (5–160 ms)", latencySegment_, true));

    auto* brCtrl = new QWidget(qualityCard);
    auto* brLay = new QHBoxLayout(brCtrl);
    brLay->setContentsMargins(0, 0, 0, 0);
    brLay->setSpacing(10);
    bitrateSlider_ = new QSlider(Qt::Horizontal, brCtrl);
    bitrateSlider_->setRange(32, 510);
    bitrateSlider_->setValue(192);
    bitrateSlider_->setFixedWidth(180);
    bitrateValueLabel_ = new QLabel("192 kbps", brCtrl);
    bitrateValueLabel_->setObjectName("MonoValue");
    bitrateValueLabel_->setMinimumWidth(68);
    connect(bitrateSlider_, &QSlider::valueChanged, this, &MainWindow::onBitrateChanged);
    brLay->addWidget(bitrateSlider_);
    brLay->addWidget(bitrateValueLabel_);
    ql->addWidget(createSettingRow("Opus Bitrate", "Applied when streaming with Opus", brCtrl, true));

    rnnoiseToggle_ = new ToggleSwitch(false, qualityCard);
    rnnoiseToggle_->setEnabled(resound::RnnoiseDenoiser::is_supported());
    connect(rnnoiseToggle_, &ToggleSwitch::toggled, this, &MainWindow::onRnnoiseToggled);
    ql->addWidget(createSettingRow(
        "Noise Suppression",
        resound::RnnoiseDenoiser::is_supported() ? "RNNoise 48 kHz mono filter on microphone uplink" : "RNNoise unavailable in this build",
        rnnoiseToggle_, false));
    lay->addWidget(qualityCard);
    lay->addStretch(1);

    scroll->setWidget(page);
    return scroll;
}

QWidget* MainWindow::buildNetworkPage() {
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    auto* page = new QWidget(scroll);
    page->setObjectName("Page");
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(24, 16, 24, 16);
    lay->setSpacing(12);

    auto* title = new QLabel("Network", page);
    title->setObjectName("PageTitle");
    lay->addWidget(title);

    auto* guardCard = createCard("LAN-Only Enforcement");
    auto* gl = static_cast<QVBoxLayout*>(guardCard->layout());
    localIpValue_ = new QLabel(QString::fromStdString(resound::detect_local_lan_ip()), guardCard);
    localIpValue_->setObjectName("MonoValue");
    gl->addWidget(createSettingRow("Local Address", "RFC 1918 / link-local / loopback interface", localIpValue_, true));

    blockedCountValue_ = new QLabel("0", guardCard);
    blockedCountValue_->setObjectName("MonoValue");
    gl->addWidget(createSettingRow("Blocked Non-LAN Attempts", "Public IPs, CGNAT, and DNS lookups are refused", blockedCountValue_, true));

    portSpin_ = new QSpinBox(guardCard);
    portSpin_->setRange(1024, 65535);
    portSpin_->setValue(resound::DEFAULT_PORT);
    portSpin_->setFixedWidth(110);
    gl->addWidget(createSettingRow("Host Port", "UDP and framed TCP listener port (TTL=1)", portSpin_, false));
    lay->addWidget(guardCard);

    auto* cliCard = createCard("Receiver Connection");
    auto* cl = static_cast<QVBoxLayout*>(cliCard->layout());
    discoveredList_ = new QListWidget(cliCard);
    discoveredList_->setFixedHeight(84);
    connect(discoveredList_, &QListWidget::itemClicked, this, &MainWindow::onServerSelected);
    cl->addWidget(discoveredList_);

    auto* scanRow = new QHBoxLayout();
    auto* scanBtn = new QPushButton("Scan LAN Hosts", cliCard);
    connect(scanBtn, &QPushButton::clicked, this, &MainWindow::onScanLanServers);
    scanRow->addWidget(scanBtn);
    scanRow->addStretch(1);
    cl->addLayout(scanRow);

    auto* form = new QFormLayout();
    form->setSpacing(10);
    clientUriEdit_ = new QLineEdit(cliCard);
    clientUriEdit_->setPlaceholderText("resound://pair?...");
    form->addRow("Pairing URI", clientUriEdit_);

    clientHostEdit_ = new QLineEdit("127.0.0.1", cliCard);
    form->addRow("Host IP (LAN)", clientHostEdit_);

    clientPortSpin_ = new QSpinBox(cliCard);
    clientPortSpin_->setRange(1, 65535);
    clientPortSpin_->setValue(resound::DEFAULT_PORT);
    form->addRow("Port", clientPortSpin_);

    clientKeyEdit_ = new QLineEdit(cliCard);
    clientKeyEdit_->setPlaceholderText("Base64url key or PIN");
    form->addRow("Pairing Key", clientKeyEdit_);

    clientTransportSegment_ = new SegmentedControl({"Wi-Fi UDP", "USB TCP"}, cliCard);
    clientTransportSegment_->setFixedWidth(200);
    connect(clientTransportSegment_, &SegmentedControl::currentIndexChanged, this, [this](int idx) {
        usingTcpClient_ = (idx == 1);
    });
    form->addRow("Transport", clientTransportSegment_);
    cl->addLayout(form);
    lay->addWidget(cliCard);
    lay->addStretch(1);

    scroll->setWidget(page);
    return scroll;
}

void MainWindow::setupTrayIcon() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
    tray_ = new QSystemTrayIcon(this);
    tray_->setIcon(style()->standardIcon(QStyle::SP_MediaVolume));
    tray_->setToolTip("ReSound");

    auto* menu = new QMenu(this);
    auto* showAct = menu->addAction("Show ReSound");
    connect(showAct, &QAction::triggered, this, [this]() {
        show();
        raise();
        activateWindow();
    });
    trayToggleAction_ = menu->addAction("Start");
    connect(trayToggleAction_, &QAction::triggered, this, &MainWindow::onToggleStartStop);
    menu->addSeparator();
    auto* quitAct = menu->addAction("Quit");
    connect(quitAct, &QAction::triggered, this, [this]() {
        quitting_ = true;
        close();
    });
    tray_->setContextMenu(menu);
    connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger) {
            setVisible(!isVisible());
        }
    });
    tray_->show();
}

void MainWindow::onFrameTick() {
    if (isHidden() || isMinimized()) return;
    const float dt = std::clamp(static_cast<float>(frameClock_.restart()) / 1000.0f, 0.001f, 0.05f);

    roleSegment_->advance(dt);
    sidebar_->advance(dt);
    pages_->advance(dt);
    statusOrb_->advance(dt);
    audioMeters_->advance(dt);
    latencyGraph_->advance(dt);
    modeSegment_->advance(dt);
    captureSegment_->advance(dt);
    codecSegment_->advance(dt);
    frameSegment_->advance(dt);
    latencySegment_->advance(dt);
    rnnoiseToggle_->advance(dt);
    clientTransportSegment_->advance(dt);
}

void MainWindow::onNavChanged(int index) {
    pages_->setCurrentIndexSmooth(index);
}

void MainWindow::onRoleChanged(int index) {
    if (engine_.is_running()) {
        stopEngine();
    }
    if (index == 1) {
        sidebar_->setCurrentIndex(3, true);
    } else {
        sidebar_->setCurrentIndex(0, true);
    }
}

void MainWindow::setPrimaryActionButton(bool running) {
    startStopBtn_->setText(running ? "Stop" : "Start");
    startStopBtn_->setObjectName(running ? "StopBtn" : "PrimaryBtn");
    startStopBtn_->style()->unpolish(startStopBtn_);
    startStopBtn_->style()->polish(startStopBtn_);
    if (trayToggleAction_) trayToggleAction_->setText(running ? "Stop" : "Start");
}

resound::AudioConfig MainWindow::readAudioConfig() const {
    resound::AudioConfig cfg;
    switch (codecIdx_) {
        case 1: cfg.codec = resound::CodecType::Pcm16; break;
        case 2: cfg.codec = resound::CodecType::Pcm32F; break;
        default: cfg.codec = resound::CodecType::Opus; break;
    }
    switch (frameMsIdx_) {
        case 0: cfg.frame_ms_x10 = 25; break;
        case 2: cfg.frame_ms_x10 = 100; break;
        case 3: cfg.frame_ms_x10 = 200; break;
        default: cfg.frame_ms_x10 = 50; break;
    }
    switch (latencyIdx_) {
        case 0: cfg.latency = resound::LatencyPreset::UltraLow; break;
        case 2: cfg.latency = resound::LatencyPreset::Balanced; break;
        case 3: cfg.latency = resound::LatencyPreset::Stable; break;
        default: cfg.latency = resound::LatencyPreset::Low; break;
    }
    cfg.opus_bitrate = static_cast<uint32_t>(bitrateSlider_->value()) * 1000u;
    cfg.enable_rnnoise = rnnoiseToggle_->isChecked();
    return cfg;
}

void MainWindow::updatePairingDisplay() {
    resound::PairingInfo info;
    info.host = resound::detect_local_lan_ip();
    info.port = engine_.is_running() && engine_.role() == resound::Role::Server
                    ? engine_.actual_port()
                    : static_cast<uint16_t>(portSpin_->value());
    info.psk_b64_or_pin = pairingKey_.to_base64url();
    info.name = resound::get_system_hostname();
    info.mode = resound::StreamMode::FullDuplex;
    info.transport = resound::TransportType::Udp;

    const QString uri = QString::fromStdString(resound::format_pairing_uri(info));
    uriEdit_->setText(uri);
    uriEdit_->setCursorPosition(0);
    qrWidget_->setText(uri);
    keyFpLabel_->setText(QString("Key %1  •  %2:%3")
                             .arg(QString::fromStdString(pairingKey_.fingerprint_hex()))
                             .arg(QString::fromStdString(info.host))
                             .arg(info.port));
    localIpValue_->setText(QString::fromStdString(info.host));
}

void MainWindow::onToggleStartStop() {
    if (engine_.is_running()) {
        stopEngine();
    } else if (roleSegment_->currentIndex() == 0) {
        startServer();
    } else {
        startClient();
    }
}

void MainWindow::startServer() {
    resound::ServerConfig cfg;
    cfg.port = static_cast<uint16_t>(portSpin_->value());
    cfg.server_name = resound::get_system_hostname();
    switch (streamModeIdx_) {
        case 1: cfg.mode = resound::StreamMode::SpeakerOnly; break;
        case 2: cfg.mode = resound::StreamMode::MicOnly; break;
        default: cfg.mode = resound::StreamMode::FullDuplex; break;
    }
    cfg.capture_source = (captureIdx_ == 1)
                             ? resound::CaptureSource::VirtualSpeakerSink
                             : resound::CaptureSource::SystemMonitor;
    cfg.audio = readAudioConfig();
    cfg.pairing_key = pairingKey_;

    if (!engine_.start_server(cfg)) {
        QMessageBox::critical(this, "Start Failed",
                              QString::fromStdString(engine_.stats().status_message));
        return;
    }

    setPrimaryActionButton(true);
    roleSegment_->setEnabled(false);
    sidebar_->setCurrentIndex(0, true);
    updatePairingDisplay();
}

void MainWindow::startClient() {
    resound::ClientConfig cfg;
    const std::string uriStr = clientUriEdit_->text().trimmed().toStdString();
    if (!uriStr.empty()) {
        resound::PairingInfo info;
        if (!resound::parse_pairing_uri(uriStr, info)) {
            QMessageBox::warning(this, "Invalid Pairing URI",
                                 "Use a valid LAN-only resound://pair?... URI (no public IPs or hostnames).");
            return;
        }
        cfg.host = info.host;
        cfg.port = info.port;
        cfg.transport = info.transport;
        cfg.mode = info.mode;
        cfg.pairing_key = resound::PairingKey::from_secret_string(info.psk_b64_or_pin);
    } else {
        cfg.host = clientHostEdit_->text().trimmed().toStdString();
        if (!resound::is_strictly_lan_ip(cfg.host)) {
            resound::record_blocked_non_lan();
            QMessageBox::warning(this, "Non-LAN Address Blocked",
                                 "ReSound only connects to local network addresses (10.x, 172.16–31.x, 192.168.x, 169.254.x, 127.0.0.1).");
            return;
        }
        cfg.port = static_cast<uint16_t>(clientPortSpin_->value());
        cfg.transport = usingTcpClient_ ? resound::TransportType::Tcp : resound::TransportType::Udp;
        const std::string keyText = clientKeyEdit_->text().trimmed().toStdString();
        if (keyText.empty()) {
            QMessageBox::warning(this, "Missing Pairing Key",
                                 "Enter the host's pairing key/PIN or paste a pairing URI.");
            return;
        }
        cfg.pairing_key = resound::PairingKey::from_secret_string(keyText);
        switch (streamModeIdx_) {
            case 1: cfg.mode = resound::StreamMode::SpeakerOnly; break;
            case 2: cfg.mode = resound::StreamMode::MicOnly; break;
            default: cfg.mode = resound::StreamMode::FullDuplex; break;
        }
    }
    cfg.client_name = resound::get_system_hostname();
    cfg.audio = readAudioConfig();

    if (!engine_.start_client(cfg)) {
        QMessageBox::critical(this, "Connection Failed",
                              QString::fromStdString(engine_.stats().status_message));
        return;
    }

    setPrimaryActionButton(true);
    roleSegment_->setEnabled(false);
    sidebar_->setCurrentIndex(0, true);
}

void MainWindow::stopEngine() {
    engine_.stop();
    setPrimaryActionButton(false);
    roleSegment_->setEnabled(true);
    sasPill_->setText("SAS —");
    audioMeters_->reset();
    latencyGraph_->clearHistory();
    statusOrb_->setState(false, false, 0.0f);
    statusHeadline_->setText("Ready to stream");
    statusDetail_->setText("Local network only • X25519 + XChaCha20-Poly1305");
    updatePairingDisplay();
}

void MainWindow::onRotateKey() {
    pairingKey_ = resound::PairingKey::generate_random();
    resound::save_pairing_key(pairingKey_);
    engine_.set_pairing_key(pairingKey_);
    updatePairingDisplay();
    pairingHint_->setText("Pairing key rotated. Re-scan QR on mobile devices.");
}

void MainWindow::onCopyPairingUri() {
    if (auto* cb = QApplication::clipboard()) {
        cb->setText(uriEdit_->text());
        pairingHint_->setText("Pairing URI copied to clipboard.");
    }
}

void MainWindow::onSetupUsbAdb() {
    const int port = engine_.is_running() && engine_.role() == resound::Role::Server
                         ? static_cast<int>(engine_.actual_port())
                         : portSpin_->value();
    QProcess proc;
    proc.start("adb", {"reverse", QString("tcp:%1").arg(port), QString("tcp:%1").arg(port)});
    if (!proc.waitForFinished(4000)) {
        pairingHint_->setText("ADB timed out. Install android-tools and enable USB Debugging.");
        return;
    }
    if (proc.exitCode() == 0) {
        pairingHint_->setText(QString("USB tunnel active on 127.0.0.1:%1.").arg(port));
    } else {
        const QString err = QString::fromUtf8(proc.readAllStandardError()).trimmed();
        pairingHint_->setText(err.isEmpty() ? "No ADB device detected." : err);
    }
}

void MainWindow::onScanLanServers() {
    discoveredList_->clear();
    const auto servers = resound::DiscoveryClient::scan(resound::DISCOVERY_PORT, 600, true);
    if (servers.empty()) {
        discoveredList_->addItem("No hosts found on LAN");
        return;
    }
    for (const auto& s : servers) {
        auto* item = new QListWidgetItem(
            QString("%1  •  %2:%3  (%4)").arg(QString::fromStdString(s.name))
                .arg(QString::fromStdString(s.host))
                .arg(s.port)
                .arg(QString::fromStdString(s.backend)));
        item->setData(Qt::UserRole, QString::fromStdString(s.host));
        item->setData(Qt::UserRole + 1, static_cast<int>(s.port));
        discoveredList_->addItem(item);
    }
}

void MainWindow::onServerSelected(QListWidgetItem* item) {
    if (!item) return;
    const QString host = item->data(Qt::UserRole).toString();
    const int port = item->data(Qt::UserRole + 1).toInt();
    if (!host.isEmpty() && port > 0) {
        clientHostEdit_->setText(host);
        clientPortSpin_->setValue(port);
        clientTransportSegment_->setCurrentIndex(0, true);
    }
}

void MainWindow::onBitrateChanged(int value) {
    bitrateValueLabel_->setText(QString("%1 kbps").arg(value));
}

void MainWindow::onSpeakerVolumeChanged(int value) {
    spkVolLabel_->setText(QString("%1%").arg(value));
    engine_.set_master_volume(static_cast<float>(value) / 100.0f);
}

void MainWindow::onMicVolumeChanged(int value) {
    micVolLabel_->setText(QString("%1%").arg(value));
    engine_.set_mic_volume(static_cast<float>(value) / 100.0f);
}

void MainWindow::onMuteToggled(bool checked) {
    spkMuteBtn_->setText(checked ? "Muted" : "Mute");
    engine_.set_muted(checked);
}

void MainWindow::onMicMuteToggled(bool checked) {
    micMuteBtn_->setText(checked ? "Muted" : "Mute");
    engine_.set_mic_muted(checked);
}

void MainWindow::onRnnoiseToggled(bool checked) {
    engine_.set_rnnoise_enabled(checked);
}

void MainWindow::onStatsTick() {
    const auto st = engine_.stats();
    blockedCountValue_->setText(QString::number(st.blocked_non_lan_packets));
    localIpValue_->setText(QString::fromStdString(st.local_lan_ip));

    const float energy = std::max({st.downlink_peak_l, st.downlink_peak_r, st.uplink_peak});
    statusOrb_->setState(st.running, st.connected, energy);
    audioMeters_->setPeaks(st.downlink_peak_l, st.downlink_peak_r, st.uplink_peak);

    if (st.running) {
        statusHeadline_->setText(st.connected ? "Streaming" : (st.role == resound::Role::Server ? "Listening on LAN" : "Connecting"));
        statusDetail_->setText(QString::fromStdString(st.status_message));
    } else {
        statusHeadline_->setText("Ready to stream");
        statusDetail_->setText("Local network only • X25519 + XChaCha20-Poly1305");
    }

    double rtt = 0.0, jit = 0.0, loss = 0.0, tx = 0.0, rx = 0.0;
    if (!st.peers.empty()) {
        for (const auto& p : st.peers) {
            rtt = std::max(rtt, p.rtt_ms);
            jit = std::max(jit, p.jitter_ms);
            loss = std::max(loss, p.loss_percent);
            tx += p.tx_kbps;
            rx += p.rx_kbps;
        }
        sasPill_->setText(QString("SAS %1").arg(QString::fromStdString(st.peers.front().sas_code)));
        latencyGraph_->pushSample(rtt, jit, loss, tx, rx);
    } else {
        sasPill_->setText("SAS —");
    }

    // Rebuild lightweight peer rows cleanly
    while (peersLayout_->count() > 0) {
        QLayoutItem* item = peersLayout_->takeAt(0);
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }
    if (st.peers.empty()) {
        noPeersLabel_ = new QLabel("No devices connected.", peersContainer_);
        noPeersLabel_->setObjectName("Muted");
        peersLayout_->addWidget(noPeersLabel_);
    } else {
        for (const auto& p : st.peers) {
            auto* rowFrame = new QFrame(peersContainer_);
            rowFrame->setObjectName("PeerRow");
            auto* rl = new QHBoxLayout(rowFrame);
            rl->setContentsMargins(12, 8, 12, 8);
            rl->setSpacing(12);

            auto* nameLbl = new QLabel(QString::fromStdString(p.name), rowFrame);
            nameLbl->setStyleSheet("font-weight: 600;");
            rl->addWidget(nameLbl, 1);

            auto* txLbl = new QLabel(p.transport == resound::TransportType::Tcp ? "USB TCP" : "Wi-Fi UDP", rowFrame);
            txLbl->setObjectName("Caption");
            rl->addWidget(txLbl);

            auto* statsLbl = new QLabel(QString("%1 ms  •  %2% loss").arg(p.rtt_ms, 0, 'f', 1).arg(p.loss_percent, 0, 'f', 1), rowFrame);
            statsLbl->setObjectName("MonoValue");
            rl->addWidget(statsLbl);

            if (st.role == resound::Role::Server) {
                auto* kickBtn = new QPushButton("Remove", rowFrame);
                kickBtn->setObjectName("DangerGhost");
                const uint32_t sid = p.session_id;
                connect(kickBtn, &QPushButton::clicked, this, [this, sid]() {
                    engine_.kick_peer(sid);
                });
                rl->addWidget(kickBtn);
            }
            peersLayout_->addWidget(rowFrame);
        }
    }
}
