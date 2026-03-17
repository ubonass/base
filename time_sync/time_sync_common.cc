#include "time_sync_common.h"

namespace base {

KalmanFilter::KalmanFilter() {
  Reset();
}

void KalmanFilter::Reset() {
  // State vector: [offset (us), drift (ppm)]
  x_[0] = 0.0;
  x_[1] = 0.0;

  // Initial error covariance — large values reflect high initial uncertainty.
  P_[0][0] = 1000.0;  // offset variance (us^2)
  P_[0][1] = 0.0;
  P_[1][0] = 0.0;
  P_[1][1] = 10.0;  // drift variance (ppm^2)

  // Process noise covariance — tuned empirically.
  Q_[0][0] = 0.1;  // phase noise (us^2)
  Q_[0][1] = 0.0;
  Q_[1][0] = 0.0;
  Q_[1][1] = 0.01;  // drift noise (ppm^2)

  last_update_us_ = CurrentTimeMicros();
}

void KalmanFilter::PredictTo(int64_t now_us) {
  double dt = (now_us - last_update_us_) / 1e6;  // convert us to seconds
  if (dt > 0) {
    Predict(dt);
    last_update_us_ = now_us;
  }
}

void KalmanFilter::Update(double meas_offset_us, double R) {
  // Innovation: difference between measurement and predicted offset.
  double y = meas_offset_us - x_[0];

  // Innovation covariance.
  double S = P_[0][0] + R;

  // Kalman gain for offset and drift states.
  double K0 = P_[0][0] / S;
  double K1 = P_[1][0] / S;

  // State update.
  x_[0] += K0 * y;
  x_[1] += K1 * y;

  // Covariance update (Joseph form simplified for scalar measurement).
  double P00_new = (1 - K0) * P_[0][0];
  double P01_new = (1 - K0) * P_[0][1];
  double P10_new = P_[1][0] - K1 * P_[0][0];
  double P11_new = P_[1][1] - K1 * P_[0][1];
  P_[0][0] = P00_new;
  P_[0][1] = P01_new;
  P_[1][0] = P10_new;
  P_[1][1] = P11_new;
}

double KalmanFilter::GetOffset() const {
  return x_[0];
}

double KalmanFilter::GetDrift() const {
  return x_[1];
}

void KalmanFilter::Predict(double dt) {
  // State transition: x = F * x, where F = [1 dt; 0 1].
  // drift (ppm) * dt (s) * 1e-6 (us/ppm/s) converts to microseconds.
  x_[0] += x_[1] * dt * 1e-6;

  // Covariance prediction: P = F * P * F^T + Q.
  double P00 =
      P_[0][0] + dt * (P_[1][0] + P_[0][1]) + dt * dt * P_[1][1] + Q_[0][0];
  double P01 = P_[0][1] + dt * P_[1][1] + Q_[0][1];
  double P10 = P_[1][0] + dt * P_[1][1] + Q_[1][0];
  double P11 = P_[1][1] + Q_[1][1];
  P_[0][0] = P00;
  P_[0][1] = P01;
  P_[1][0] = P10;
  P_[1][1] = P11;
}

}  // namespace base
