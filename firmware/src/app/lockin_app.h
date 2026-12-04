/*
 * lockin_app.h - main-loop side of the two-channel lock-in (D3, D14, D42):
 * SCPI-style configuration commands and the "meas?" output stage.
 *
 *   freq [hz[.mHz] [amp] | stop]  excite PA4 at f and run the lock-in
 *   harm <k>        demodulate at k * f
 *   decim <M>       boxcar decimation, power of two 1..64
 *   sync <on|off>   sync filter instead of the boxcar (f <= fs/50, D40)
 *   alpha <q31>     IIR coefficient alpha_q31, computed on the host (D10)
 *   order <1..4>    IIR poles
 *   reflag <0|1>    reference lag in samples (D43 note; 1 = compensated)
 *   meas?           R, theta, Vrms per channel and H = Z2 / Z1
 *   ref? [part]     ISR demodulation reference block for the D12 check
 *
 * A configuration change while running restarts excitation and lock-in
 * (filters start from zero); "meas?" reports n, the outputs since then.
 */
#ifndef LOCKIN_APP_H
#define LOCKIN_APP_H

void lockin_app_cmd_freq(int argc, char **argv);
void lockin_app_cmd_harm(int argc, char **argv);
void lockin_app_cmd_decim(int argc, char **argv);
void lockin_app_cmd_sync(int argc, char **argv);
void lockin_app_cmd_alpha(int argc, char **argv);
void lockin_app_cmd_order(int argc, char **argv);
void lockin_app_cmd_reflag(int argc, char **argv);
void lockin_app_cmd_meas(int argc, char **argv);
void lockin_app_cmd_ref(int argc, char **argv);

#endif /* LOCKIN_APP_H */
