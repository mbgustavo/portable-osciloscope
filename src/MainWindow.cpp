#include "MainWindow.h"

#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

MainWindow::MainWindow(const AudioResult& audioResult, const std::vector<AudioInputDevice>& devices,
                       std::optional<int> defaultDevice, QWidget* parent)
    : QMainWindow(parent) {
  setWindowTitle("Osciloscope");
  resize(960, 540);

  const QString status =
      audioResult.succeeded()
          ? QStringLiteral("Audio backend available")
          : QStringLiteral("Audio backend unavailable: %1").arg(QString::fromStdString(audioResult.detail));
  auto* container = new QWidget(this);
  auto* layout = new QVBoxLayout(container);
  statusLabel_ = new QLabel(status, container);
  auto* statusLabel = statusLabel_;
  statusLabel->setObjectName(QStringLiteral("audioStatus"));
  statusLabel->setAlignment(Qt::AlignCenter);
  layout->addWidget(statusLabel);

  deviceSelector_ = new QComboBox(container);
  deviceSelector_->setObjectName(QStringLiteral("inputDeviceSelector"));
  deviceSelector_->setAccessibleName(QStringLiteral("Input Device"));
  if (!audioResult.succeeded()) {
    deviceSelector_->addItem(QStringLiteral("Audio backend unavailable"));
  } else if (devices.empty()) {
    deviceSelector_->addItem(QStringLiteral("No input devices available"));
  } else {
    for (const auto& device : devices) {
      deviceSelector_->addItem(QString::fromStdString(device.name), device.index);
    }
    if (defaultDevice.has_value()) {
      const int defaultRow = deviceSelector_->findData(*defaultDevice);
      if (defaultRow >= 0) {
        deviceSelector_->setCurrentIndex(defaultRow);
      }
    }
  }
  deviceSelector_->setEnabled(audioResult.succeeded() && !devices.empty());
  layout->addWidget(deviceSelector_);
  startButton_ = new QPushButton(QStringLiteral("Start Capture"), container);
  startButton_->setObjectName(QStringLiteral("startCaptureButton"));
  startButton_->setEnabled(audioResult.succeeded() && !devices.empty());
  stopButton_ = new QPushButton(QStringLiteral("Stop Capture"), container);
  stopButton_->setObjectName(QStringLiteral("stopCaptureButton"));
  stopButton_->setEnabled(false);
  layout->addWidget(startButton_);
  layout->addWidget(stopButton_);
  setCentralWidget(container);
}

void MainWindow::setCaptureState(AudioStreamState state, const QString& detail) {
  if (startButton_ == nullptr || stopButton_ == nullptr) {
    return;
  }
  const bool running = state == AudioStreamState::Running;
  // Keep the selector available as the gate for starting capture on a valid device.
  startButton_->setEnabled(!running && deviceSelector_->isEnabled());
  stopButton_->setEnabled(running || state == AudioStreamState::Error);
  if (!detail.isEmpty()) {
    statusLabel_->setText(detail);
  } else if (state == AudioStreamState::Running) {
    statusLabel_->setText(QStringLiteral("Audio capture running"));
  } else if (state == AudioStreamState::Idle) {
    statusLabel_->setText(QStringLiteral("Audio capture stopped"));
  } else if (state == AudioStreamState::Error) {
    statusLabel_->setText(QStringLiteral("Audio capture error"));
  }
}

std::optional<int> MainWindow::selectedInputDevice() const {
  if (deviceSelector_ == nullptr || !deviceSelector_->isEnabled() || deviceSelector_->currentIndex() < 0) {
    return std::nullopt;
  }
  bool validIndex = false;
  const int index = deviceSelector_->currentData().toInt(&validIndex);
  return validIndex ? std::optional<int>(index) : std::nullopt;
}
