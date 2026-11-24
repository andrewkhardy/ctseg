// Copyright (c) 2022--present, The Simons Foundation
// Copyright (c) 2022--present, Max Planck Institute for Polymer Research, Mainz, Germany
// This file is part of TRIQS/ctseg and is licensed under the terms of GPLv3 or later.
// SPDX-License-Identifier: GPL-3.0-or-later
// See LICENSE in the root of this distribution for details.

#pragma once

#include <triqs/gfs.hpp>
#include <triqs/operators/many_body_operator.hpp>
using namespace triqs::gfs;

namespace triqs_ctseg {

  /// Parameters used for constructing the solver class.
  struct constr_params_t {

    /// Inverse temperature \f$ \beta \f$.
    double beta;

    /// Structure of the Green's function (names and sizes of blocks).
    gf_struct_t gf_struct;

    /// Number of time slices for fermionic functions.
    int n_tau = 10001;

    /// Number of time slices for bosonic functions.
    int n_tau_bosonic = 10001;
  };

  //---------------------------------------------

  /// Parameters passed to the ``solve()`` method of the solver class.
  struct solve_params_t {

    /// Quartic part of the local Hamiltonian.
    triqs::operators::many_body_operator h_int;

    /// Quandratic part of the local Hamiltonian (including chemical potential).
    triqs::operators::many_body_operator h_loc0;

    /// Number of points on which to measure \f$ G(\tau) \f$ / \f$ F(\tau) \f$ (defaults to ``n_tau``).
    int n_tau_G = 0;

    /// Number of points on which to measure 2-point functions (defaults to ``n_tau_bosonic``.)
    int n_tau_chi2 = 0;

    /// DLR frequency cutoff.
    double dlr_omega_max = 100;

    /// DLR precision.
    double dlr_epsilon = 1e-8;

    /// Number of bosonic M-frequency points on which to measure vertex functions.
    int n_w_b_vertex = 10;

    /// Number of fermionic M-frequency points on which to measure vertex functions.
    int n_w_f_vertex = 10;

    /// Number of QMC cycles.
    int n_cycles;

    /// Moves per measurement (one QMC cycle). -1: chosen by the solver (length_cycle_used), as cthyb does. Cycles of
    /// one move after the warmup give tau, the autocorrelation time of the densities in moves; the first twentieth of
    /// n_cycles, half at about tau and half at 2 tau moves per cycle, gives the time of a move and the fixed time of a
    /// cycle (the measurements); the rest runs at the L >= 1 that minimises the time per independent measurement,
    /// (L t_move + t_fixed) coth(L / (2 tau)), the same on every rank.
    int length_cycle = -1;

    /// Largest length_cycle the solver may choose (length_cycle = -1)
    int max_length_cycle = 5000;

    /// Number of QMC moves between two measurements of g3w (defaults to ``length_cycle``).
    /// Must be a multiple of ``length_cycle``; with length_cycle=-1 it is rounded to the nearest
    /// multiple of the auto-determined value.
    int length_cycle_g3 = 0;

    /// Number of cycles for thermalization (-1: automatic convergence detection)
    int n_warmup_cycles = -1;

    /// Maximum number of warmup cycles when using automatic warmup (safety cap)
    int max_warmup_cycles = 100000;

    /// Seed for random number generator, the same on every MPI rank (TRIQS's random_generator gives
    /// each rank its own stream, and throws if the ranks' seeds differ).
    int random_seed = 34788;

    /// Name of random number generator.
    std::string random_name = "";

    /// Maximum runtime in seconds, use -1 to set infinite.
    int max_time = -1;

    /// Verbosity level.
    int verbosity = mpi::communicator().rank() == 0 ? 3 : 0;

    // -------- Move control --------------

    /// Whether to perform the move insert segment.
    bool move_insert_segment = true;

    /// Whether to perform the move remove segment.
    bool move_remove_segment = true;

    /// Whether to perform the move double insert segment.
    bool move_double_insert_segment = true;

    /// Whether to perform the move double remove segment.
    bool move_double_remove_segment = true;

    /// Whether to perform the move move segment.
    bool move_move_segment = true;

    /// Whether to perform the move split segment.
    bool move_split_segment = true;

    /// Whether to perform the move group into spin segment.
    bool move_regroup_segment = true;

    /// Whether to perform the move insert spin segment.
    bool move_insert_spin_segment = true;

    /// Whether to perform the move remove spin segment.
    bool move_remove_spin_segment = true;

    /// Whether to perform the move insert spin segment.
    bool move_split_spin_segment = true;

    /// Whether to perform the move remove spin segment.
    bool move_regroup_spin_segment = true;

    /// Whether to perform the move swap spin lines.
    bool move_swap_spin_lines = true;

    // -------- Measure control --------------

    /// Whether to measure the perturbation order histograms (order in Delta and Jperp).
    bool measure_pert_order = true;

    /// Whether to measure \f$ G(\tau) \f$.
    bool measure_G_tau = true;

    /// Whether to measure \f$ F(\tau) \f$.
    bool measure_F_tau = false;

    /// Whether to measure \f$ G(i\nu) \f$ directly in Matsubara frequencies, using NFFT (see measures/G_F_iw).
    bool measure_G_iw = false;

    /// Whether to measure \f$ F(i\nu) \f$ along with \f$ G(i\nu) \f$ (needs a rotationally invariant interaction, as F(tau)).
    bool measure_F_iw = false;

    /// Number of positive fermionic Matsubara frequencies of \f$ G(i\nu) \f$ / \f$ F(i\nu) \f$ (0: cover every
    /// frequency of the chi3 DLR2D mesh and the DLR nodes of dlr_wmax, dlr_eps).
    int n_iw_G = 0;

    /// Whether to measure densities.
    bool measure_densities = true;

    /// Whether to measure the average sign.
    bool measure_average_sign = true;

    /// Whether to measure \f$ \langle n(0) n(0) \rangle \f$.
    bool measure_nn_static = false;

    /// Whether to measure \f$ \langle n(\tau) n(0) \rangle \f$.
    bool measure_nn_tau = false;

    /// Whether to measure \f$ \langle n(\nu)n(0) \rangle \f$.
    bool measure_nn_nu_dlr = false;

    /// Whether to measure \f$ \langle S_x(\tau) S_x(0) \rangle \f$.
    bool measure_Sperp_tau = false;

    /// Whether to measure state histograms.
    bool measure_state_hist = false;

    /// Whether to measure three-point correlation function.
    bool measure_g2w = false;

    /// Whether to measure four-point correlation function.
    bool measure_g3w = false;

    /// Whether to measure chi3(nu1, nu2) on DLR2D mesh using NFFT (see measures/chi3)
    bool measure_chi3 = false;

    /// Whether to measure the three-leg vertex Lambda^ch, Lambda^sp (z component) on the chi3 DLR2D mesh, from improved
    /// estimators, single orbital only (see measures/vertex3)
    bool measure_vertex3 = false;

    /// With measure_vertex3, also store the channel-projected chi3, eta, etabar, zeta it is assembled from (vertex3_terms)
    bool measure_vertex3_terms = false;

    /// Whether to measure chi4(Omega, nu, nu') using NFFT (see measures/chi4)
    bool measure_chi4 = false;

    /// DLR energy cutoff for chi3 DLR2D mesh
    double dlr_wmax = 10.0;

    /// DLR precision for chi3 DLR2D mesh
    double dlr_eps = 1e-10;

    /// Whether to compress the DLR2D grid
    bool dlr2d_compress_grid = true;

    /// Number of fermionic Matsubara frequencies for chi4
    int n_w_chi4_f = 10;

    /// Number of bosonic Matsubara frequencies for chi4
    int n_w_chi4_b = 10;

    /// NFFT buffer size for G_iw/chi3/chi4 measurements
    int nfft_buf_size = 100000;

    /// NFFT tolerance for G_iw/chi3/chi4 measurements
    double nfft_tol = 1e-8;

    // -------- Misc parameters --------------

    /// Threshold below which the imaginary part of the local Hamiltonian h_loc0 is set to zero
    /// (CT-SEG uses a real h_loc0); above it the solver errors. Raise to accept a larger
    /// imaginary part.
    double imag_threshold = 1.e-13;

    /// The maximum size of the determinant matrix before a resize.
    int det_init_size = 100;

    /// Max number of ops before testing the accuracy of \f$ \det(M) \f$ and \f$ M^{-1} \f$.
    int det_n_operations_before_check = 100;

    /// Threshold for determinant precision warnings.
    double det_precision_warning = 1.e-8;

    /// Threshold for determinant precision error.
    double det_precision_error = 1.e-5;

    /// Bound for the determinant matrix being singular (if \f$ < 0 \f$, checks for subnormal numbers).
    double det_singular_threshold = -1;

    /// Maximum order for the perturbation order histograms.
    int histogram_max_order = 1000;

    /// Output characteristic configurations in a separate file.
    bool visualize_config = false;
  };

  /// A struct combining both constr_params_t and solve_params_t
  struct params_t : constr_params_t, solve_params_t {
    params_t(constr_params_t const &constr_params_, solve_params_t const &solve_params_)
       : constr_params_t{constr_params_}, solve_params_t{solve_params_} {}
  };

  /// Write all containers to hdf5 file
  void h5_write(h5::group h5group, std::string subgroup_name, constr_params_t const &c);

  /// Reads all containers from hdf5 file
  void h5_read(h5::group h5group, std::string subgroup_name, constr_params_t &c);

  /// Write all containers to hdf5 file
  void h5_write(h5::group h5group, std::string subgroup_name, solve_params_t const &c);

  /// Reads all containers from hdf5 file
  void h5_read(h5::group h5group, std::string subgroup_name, solve_params_t &c);

} // namespace triqs_ctseg
