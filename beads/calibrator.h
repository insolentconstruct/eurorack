// Copyright 2019 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
// 
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
// 
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
// 
// See http://creativecommons.org/licenses/MIT/ for more information.
//
// -----------------------------------------------------------------------------
//
// Scale/offset computation for channel calibration.

#ifndef BEADS_CALIBRATOR_H_
#define BEADS_CALIBRATOR_H_

#include <algorithm>

#include "stmlib/stmlib.h"

#include "beads/cv_reader.h"
#include "beads/normalization_detector.h"
#include "beads/settings.h"

namespace beads {

class CalibratorChannel {
 public:
  CalibratorChannel() { }
  ~CalibratorChannel() { }

  void Init() {
    measurement_[0] = measurement_[1] = 0.0f;
    expected_value_[0] = expected_value_[1] = 0.0f;
  }

  void Acquire(int step, float measurement, float expected_value) {
    measurement_[step] = measurement;
    expected_value_[step] = expected_value;
  }

  inline float scale() const {
    float d = measurement_[1] - measurement_[0];
    if (d == 0.0f) {
      return 0.0f;
    }
    return (expected_value_[1] - expected_value_[0]) / d;
  }

  inline float offset() const {
    return expected_value_[0] - scale() * measurement_[0];
  }

 private:
  float measurement_[2];
  float expected_value_[2];

  DISALLOW_COPY_AND_ASSIGN(CalibratorChannel);
};

class Calibrator {
 public:
  Calibrator() { }
  ~Calibrator() { }
  
  void Init(
      Settings* settings,
      CvReader* cv_reader,
      NormalizationDetector* normalization_detector) {
    cv_reader_ = cv_reader;
    normalization_detector_ = normalization_detector;
    calibrator_[0].Init();
    calibrator_[1].Init();
    settings_ = settings;
  }
  
  // A run measures into its own copy: the calibration in use and in flash
  // changes only when Save takes a completed run.
  inline void Start() {
    const AdcCalibrationData* c = settings_->persistent_data().adc_calibration;
    std::copy(&c[0], &c[CV_ADC_CHANNEL_LAST], &calibration_data_[0]);
    normalization_detector_->Stop();
  }
  
  inline void ResumeNormalization() { normalization_detector_->Start(); }

  inline void CalibrateOffsets() {
    for (int i = 0; i < CV_ADC_CHANNEL_LAST; ++i) {
      if (i != CV_ADC_CHANNEL_PITCH && i != CV_ADC_CHANNEL_DENSITY) {
        calibration_data_[i].offset = -calibration_data_[i].scale * \
            cv_reader_->unscaled_cv(CvAdcChannel(i));
      }
    }
    ResumeNormalization();
  }
  
  inline bool Calibrate(CvAdcChannel channel, int step, float expected_value) {
    CalibratorChannel* c = \
        &calibrator_[channel == CV_ADC_CHANNEL_PITCH ? 0 : 1];
    c->Acquire(step, cv_reader_->unscaled_cv(channel), expected_value);
    if (step == 1) {
      float scale = c->scale();
      float expected_scale = channel == CV_ADC_CHANNEL_PITCH ? -120.0f : -2.0f;
      if (fabsf((scale - expected_scale) / expected_scale) > 0.1f) {
        return false;
      }
      calibration_data_[channel].scale = c->scale();
      calibration_data_[channel].offset = c->offset();
    }
    return true;
  }
  
  inline const AdcCalibrationData* calibration_data() const {
    return calibration_data_;
  }

  inline bool Save() { return Save(calibration_data_); }

  // Settings keep the calibration that will be loaded on reboot.
  inline bool Save(const AdcCalibrationData* data) {
    PersistentData* p = settings_->mutable_persistent_data();
    PersistentData candidate = *p;
    std::copy(&data[0], &data[CV_ADC_CHANNEL_LAST], candidate.adc_calibration);
    // A rejected calibration never reaches the CVs (#481).
    if (!settings_->CalibrationPlausible(candidate)) {
      return false;
    }
    AdcCalibrationData* c = p->adc_calibration;
    AdcCalibrationData previous[CV_ADC_CHANNEL_LAST];
    std::copy(&c[0], &c[CV_ADC_CHANNEL_LAST], &previous[0]);
    Publish(data);
    const bool saved = settings_->SavePersistentData();
    PersistentData durable;
    if (!saved) {
      Publish(settings_->ReadPersistentData(&durable)
          ? durable.adc_calibration : previous);
    }
    return saved;
  }
  
 private:
  // Masked, so no audio block reads half of one calibration.
  void Publish(const AdcCalibrationData* data) {
    AdcCalibrationData* c = \
        settings_->mutable_persistent_data()->adc_calibration;
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    std::copy(&data[0], &data[CV_ADC_CHANNEL_LAST], c);
    if (settings_->FeatureValue(FEATURE_TIME_CV_RANGE)) {
      cv_reader_->RefreshFineTimeCv(c[CV_ADC_CHANNEL_TIME]);
    }
    __set_PRIMASK(primask);
  }

  CalibratorChannel calibrator_[2];
  
  AdcCalibrationData calibration_data_[CV_ADC_CHANNEL_LAST];
  CvReader* cv_reader_;
  NormalizationDetector* normalization_detector_;
  Settings* settings_;
  
  DISALLOW_COPY_AND_ASSIGN(Calibrator);
};

}  // namespace beads

#endif  // BEADS_CALIBRATOR_H_
