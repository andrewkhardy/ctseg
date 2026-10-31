# Copyright (c) 2026--present, The Simons Foundation
# This file is part of TRIQS/ctseg and is licensed under the terms of GPLv3 or later.
# SPDX-License-Identifier: GPL-3.0-or-later
# See LICENSE in the root of this distribution for details.

# Validate G(i nu), F(i nu) (NFFT, measures/G_F_iw) against G(tau), F(tau) of the same run.
# Both use the same Monte Carlo values; G_tau bins them at the closest tau point, G_iw transforms
# them exactly, so the trapezoid transform of the binned G_tau agrees with G_iw up to the binning
# error, O((nu dtau)^2), at low frequency. The default window must cover the chi3 DLR2D mesh and
# the DLR nodes.

from triqs.gfs import *
from triqs.mesh import MeshDLR2DImFreq, MeshDLRImFreq
from triqs.operators import n
import triqs.utility.mpi as mpi
import numpy as np
from triqs_ctseg import Solver

# Parameters
beta = 10
U = 4.0
mu = U / 2
eps = 0.2
n_tau = 2051
dlr_wmax, dlr_eps = 10.0, 1e-10

# Solver construction
gf_struct = [('down', 1), ('up', 1)]
S = Solver(gf_struct=gf_struct, beta=beta, n_tau=n_tau)

# Hybridization
iw_mesh = MeshImFreq(beta, 'Fermion', n_tau // 2)
delta_iw = GfImFreq(indices=[0], mesh=iw_mesh)
delta_iw << inverse(iOmega_n - eps)
S.Delta_tau["up"] << Fourier(delta_iw)
S.Delta_tau["down"] << Fourier(delta_iw)

solve_params = {
    "h_int": U * n("up", 0) * n("down", 0),
    "h_loc0": -mu * (n("up", 0) + n("down", 0)),
    "length_cycle": 50,
    "n_warmup_cycles": 2000,
    "n_cycles": 20000,
    "random_seed": 12345,
    "measure_G_tau": True,
    "measure_F_tau": True,
    "measure_G_iw": True,
    "measure_F_iw": True,
    "dlr_wmax": dlr_wmax,
    "dlr_eps": dlr_eps,
}
S.solve(**solve_params)

if mpi.is_master_node():
    res = S.results

    # -- The default window covers the chi3 mesh and the DLR nodes: n in [-n_iw, n_iw)
    n_iw = len(res.G_iw['up'].mesh) // 2
    max_n = MeshDLR2DImFreq(beta, dlr_wmax, dlr_eps, 'PH', True).max_n
    for sym in (False, True):
        for nu in MeshDLRImFreq(beta, 'Fermion', dlr_wmax, dlr_eps, sym):
            m = nu.index
            max_n = max(max_n, m, -m - 1)
    print(f"G_iw window n_iw = {n_iw}, needed {max_n + 1}")
    assert n_iw == max_n + 1

    # -- Trapezoid transform of the binned G_tau, F_tau at |n| <= 10
    tau = np.linspace(0, beta, n_tau)
    w = np.full(n_tau, beta / (n_tau - 1))
    w[[0, -1]] /= 2
    nn = np.arange(-10, 10)
    iw = 1j * (2 * nn + 1) * np.pi / beta
    phase = w[None, :] * np.exp(iw[:, None] * tau[None, :])

    for name, g_tau, g_iw in (('G', res.G_tau, res.G_iw), ('F', res.F_tau, res.F_iw)):
        for bl in ('up', 'down'):
            ref = phase @ g_tau[bl].data[:, 0, 0]
            val = g_iw[bl].data[nn + n_iw, 0, 0]
            err = np.abs(val - ref).max() / np.abs(ref).max()
            print(f"{name}_iw[{bl}] vs transform of {name}_tau: rel diff {err:.2e}")
            assert err < 1e-3, f"{name}_iw[{bl}] does not match {name}_tau: {err:.2e}"

    print("PASSED: G_iw, F_iw agree with G_tau, F_tau")
