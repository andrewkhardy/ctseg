"""
Post-processing routines for the CT-SEG solver.

This module contains self-energy extraction (Dyson or improved estimator), on a regular Matsubara mesh
(postprocess_sigma) or from DLR fits at Delta's DLR nodes (postprocess_sigma_dlr, dlr=True),
polarizability and screened interaction calculations, and related helpers.
"""

import triqs.utility.mpi as mpi
import numpy as np
from itertools import product

from triqs.gfs import (
    MeshImFreq, Gf, BlockGf, iOmega_n,
    make_gf_dlr, make_gf_dlr_imfreq, make_hermitian
)
from triqs.gfs.tools import make_zero_tail, inverse
from triqs.operators.util.extractors import extract_U_dict2, dict_to_matrix

from triqs.solver_utils import (tail_fit, fit_gf_dlr_moments, orbitals, static_density_interaction,
                                density_interaction, charge_susceptibility, polarization)


# =============================================================================
# Helpers: color <-> block index mapping
# =============================================================================

def build_color_tables(gf_struct):
    """Build per-color lookup tables for a gf_struct.

    Returns (block_name, index_in_block, orbital), lists of length n_color.
    The orbital index counts up/down orbitals separately, so that each
    spin sector yields 0..n_orb-1.
    """
    block_name, index_in_block, orbital = [], [], []
    offsets = {"up": 0, "dn": 0}
    for blk_name, blk_dim in gf_struct:
        key = "up" if blk_name[:2] == "up" else "dn"
        for i in range(blk_dim):
            block_name.append(blk_name)
            index_in_block.append(i)
            orbital.append(offsets[key] + i)
        offsets[key] += blk_dim
    return block_name, index_in_block, orbital


# =============================================================================
# Interaction tensor extraction
# =============================================================================

def _dd_to_4idx(direct, exchange):
    """Expand a density-density matrix into a 4-index tensor.

    direct[i, j]   -> entries of type (i, j, i, j)
    exchange[i, j] -> entries of type (i, j, j, i) and (i, i, j, j), for i != j
    """
    n = direct.shape[0]
    out = np.zeros((n, n, n, n), dtype=complex)
    for i, j in product(range(n), repeat=2):
        out[i, j, i, j] = direct[i, j]
        if i != j:
            out[i, j, j, i] = exchange[i, j]
            out[i, i, j, j] = exchange[i, j]
    return out


def _dd_matrix_to_4idx(M):
    """Split a 2n_orb x 2n_orb density-density matrix (up/down layout) into
    direct (opposite-spin) and exchange (direct - same-spin) blocks, then
    expand to a 4-index tensor."""
    n_orb = M.shape[0] // 2
    direct = M[:n_orb, n_orb:2*n_orb]
    exchange = direct - M[:n_orb, :n_orb]
    return _dd_to_4idx(direct, exchange)


def extract_u_tensor_from_h_int(h_int, gf_struct, return_4idx=False):
    """
    Return U tensor in density-density basis from a Coulomb many-body operator h_int.
    If return_4idx is True, construct the full 4-index Uijkl tensor.
    """
    U_dd = dict_to_matrix(extract_U_dict2(h_int), gf_struct=gf_struct)
    return _dd_matrix_to_4idx(U_dd) if return_4idx else U_dd


# =============================================================================
# Spectral truncation
# =============================================================================

# =============================================================================
# Screening matrix extraction
# =============================================================================

def _assemble_color_gf(src_block2gf, block_name, index_in_block):
    """Assemble a (n_color, n_color)-target Gf from a Block2Gf by picking
    the (index_in_block[c1], index_in_block[c2]) slot of block
    (block_name[c1], block_name[c2]) for each color pair."""
    n_color = len(block_name)
    mesh = src_block2gf[block_name[0], block_name[0]].mesh
    out = Gf(mesh=mesh, target_shape=(n_color, n_color))
    for c1, c2 in product(range(n_color), repeat=2):
        out.data[:, c1, c2] = (
            src_block2gf[block_name[c1], block_name[c2]].data[:, index_in_block[c1], index_in_block[c2]]
        )
    return out


def extract_screen_matrix_from_D0(blk2_D0_dlr, gf_struct, return_4idx=False):
    """D0(i nu = 0) in the color basis, read at the nu = 0 node of the bosonic DLR mesh."""
    block_name, index_in_block, _ = build_color_tables(gf_struct)
    D0_iw = _assemble_color_gf(blk2_D0_dlr, block_name, index_in_block)
    w0_idx = next(k for k, iw in enumerate(D0_iw.mesh) if iw.index == 0)
    Dw0_dd = D0_iw.data[w0_idx].real

    return _dd_matrix_to_4idx(Dw0_dd) if return_4idx else Dw0_dd


# =============================================================================
# Hartree-Fock self-energy
# =============================================================================

def compute_sigma_hartreefock(solver):
    """
    Compute the static Hartree-Fock self-energy with density-density interactions.
    """
    mpi.report('\nEvaluating static impurity self-energy analytically in density-density basis:')

    block_name, index_in_block, _ = build_color_tables(solver.gf_struct)
    n_color = len(block_name)

    V = extract_u_tensor_from_h_int(h_int=solver.h_int, gf_struct=solver.gf_struct)
    if solver.D0_iw_dlr is not None:
        V += extract_screen_matrix_from_D0(solver.D0_iw_dlr, solver.gf_struct)

    densities = np.array([
        solver.results.densities[block_name[c]][index_in_block[c]]
        for c in range(n_color)
    ], dtype=float)

    # For each color c1, Sigma_HF_diag[c1] = sum_c2 V[c1,c2] * densities[c2]
    hf_per_color = V.real @ densities

    Sigma_HartreeFock = {}
    c = 0
    for blk_name, blk_dim in solver.gf_struct:
        Sigma_HartreeFock[blk_name] = np.diag(hf_per_color[c:c + blk_dim]).astype(float)
        c += blk_dim
    return Sigma_HartreeFock


# =============================================================================
# Self-energy post-processing
# =============================================================================

def postprocess_sigma(
    solver,
    symmetrize_func=None,
    **post_proc_params
):
    """
    Post-process the self-energy from the CT-SEG solver.

    Steps:
    1. Fourier transform G(tau) to G(iw)
    2. Compute fermionic Weiss field g(iw) from Delta(tau)
    3. Compute static self-energy Sigma_HF (analytically or via tail fitting)
    4. Compute dynamic self-energy Sigma(iw) (Dyson or improved estimator)
    5. Tail fitting on Sigma(iw)
    6. Extract dynamic part (Sigma - Sigma_HF)
    """
    from triqs.gfs import iOmega_n
    from triqs.gfs.tools import inverse

    degenerate_blk = post_proc_params['degenerate_blk']

    def symmetrize(gf):
        if symmetrize_func is not None and degenerate_blk:
            gf << symmetrize_func(gf, degenerate_blk)

    mesh = MeshImFreq(beta=solver.beta, statistic="Fermion", n_iw=solver.n_iw)
    Sigma_iw = BlockGf(mesh=mesh, gf_struct=solver.gf_struct)
    Sigma_iw.zero()
    G_iw = Sigma_iw.copy()
    G0_iw = Sigma_iw.copy()

    # 1. Fourier transform G(tau) to G(iw)
    Gf_known_moments = make_zero_tail(G_iw, n_moments=2)
    for i, bl in enumerate(G_iw.indices):
        Gf_known_moments[i][1] = np.eye(G_iw[bl].target_shape[0])
        G_iw[bl].set_from_fourier(solver.results.G_tau[bl], Gf_known_moments[i])
    G_iw << make_hermitian(G_iw)
    symmetrize(G_iw)

    # 2. Compute fermionic Weiss field g(iw)
    Delta_iw = BlockGf(mesh=mesh, gf_struct=solver.gf_struct)
    Delta_known_moments = make_zero_tail(Delta_iw, n_moments=1)
    for i, bl in enumerate(solver.Delta_tau.indices):
        Delta_iw[bl].set_from_fourier(solver.Delta_tau[bl], Delta_known_moments[i])
        G0_iw[bl] << inverse(iOmega_n - solver.h_loc0_mat[i] - Delta_iw[bl])
    G0_iw << make_hermitian(G0_iw)
    symmetrize(G0_iw)

    def _report_sigma_hf(hf_dict):
        for blk_name, hf_val in hf_dict.items():
            mpi.report(f"Sigma_HF {blk_name}:")
            mpi.report(f"    {hf_val}")
        mpi.report("")

    # 3. Compute the HF self-energy
    if post_proc_params['analytic_hf']:
        Sigma_HartreeFock = compute_sigma_hartreefock(solver)

        if symmetrize_func is not None and degenerate_blk:
            Sigma_HF_list = symmetrize_func(list(Sigma_HartreeFock.values()), degenerate_blk)
            Sigma_HartreeFock = dict(zip(Sigma_HartreeFock.keys(), Sigma_HF_list))

        _report_sigma_hf(Sigma_HartreeFock)
        solver.Sigma_moments = {
            blk_name: np.array([hf_val], dtype=complex)
            for blk_name, hf_val in Sigma_HartreeFock.items()
        }
    else:
        Sigma_HartreeFock = None
        solver.Sigma_moments = None

    # 4. Compute self-energy
    if solver.results.F_tau is None:
        mpi.report("F(tau) is not measured -> Compute the self-energy via the Dyson equation.\n")
        Sigma_iw = inverse(G0_iw) - inverse(G_iw)
    else:
        mpi.report("F(tau) is measured -> Compute the self-energy via the improved estimator.\n")
        F_iw = G_iw.copy()
        F_iw << 0.0
        F_known_moments = make_zero_tail(F_iw, n_moments=1)
        for i, bl in enumerate(F_iw.indices):
            F_iw[bl].set_from_fourier(solver.results.F_tau[bl], F_known_moments[i])
        F_iw << make_hermitian(F_iw)
        symmetrize(F_iw)

        for block, fw in F_iw:
            for iw in fw.mesh:
                Sigma_iw[block][iw] = fw[iw] / G_iw[block][iw]

    Sigma_iw << make_hermitian(Sigma_iw)
    symmetrize(Sigma_iw)

    if post_proc_params['perform_tail_fit']:
        Sigma_iw = tail_fit(
            Sigma_iw,
            fit_min_n=post_proc_params['fit_min_n'],
            fit_max_n=post_proc_params['fit_max_n'],
            fit_min_w=post_proc_params['fit_min_w'],
            fit_max_w=post_proc_params['fit_max_w'],
            fit_max_moment=post_proc_params['fit_max_moment'],
            fit_known_moments=None,
        )

    Sigma_iw << make_hermitian(Sigma_iw)
    symmetrize(Sigma_iw)

    # 5. Update G(iw) with the fitted self-energy
    G_iw << inverse(inverse(G0_iw) - Sigma_iw)
    G_iw << make_hermitian(G_iw)
    symmetrize(G_iw)

    if Sigma_HartreeFock is None:
        Sigma_HartreeFock = {block: gf.fit_hermitian_tail()[0][0] for block, gf in Sigma_iw}
        mpi.report("Extracting the static self-energy via tail fitting:")
        _report_sigma_hf(Sigma_HartreeFock)

    # 6. Extract the dynamic part (Sigma - Sigma_HF)
    Sigma_dynamic = Sigma_iw.copy()
    for bl, g in Sigma_dynamic:
        g << g - Sigma_HartreeFock[bl]

    return {
        'G_iw': G_iw,
        'G_tau': solver.results.G_tau,
        'Sigma_iw': Sigma_iw,
        'Sigma_dynamic': Sigma_dynamic,
        'Sigma_HartreeFock': list(Sigma_HartreeFock.values()),
    }


def postprocess_sigma_dlr(solver, fit_eps, symmetrize_func=None, degenerate_blk=None):
    """G and Sigma at the nodes of Delta's DLR mesh (dlr=True), as CT-HYB's DLR mode: the measured G(tau) and F(tau)
    fitted onto the DLR of (w_max, fit_eps) with their 1/iw moments held (triqs.solver_utils.fit_gf_dlr_moments; fit_eps,
    about the noise of G(tau), is the caller's) and evaluated at Delta's nodes, the identity for
    G and Sigma(i w -> infty) = Sigma_HartreeFock (compute_sigma_hartreefock, D0's Hartree term included) for F = Sigma G.
    Sigma_iw = F G^-1 when F is measured, else G0^-1 - G^-1 = i w - h_loc0 - Delta - G^-1 on the same nodes."""
    def symmetrize(gf):
        if symmetrize_func is not None and degenerate_blk:
            gf << symmetrize_func(gf, degenerate_blk)

    if fit_eps is None:
        raise ValueError("dlr=True needs fit_eps, the accuracy of the DLR fit of G(tau) and F(tau), about their noise")
    Delta_iw = solver.Delta_iw_dlr
    mesh = Delta_iw.mesh
    hf = compute_sigma_hartreefock(solver)
    if symmetrize_func is not None and degenerate_blk:
        hf = dict(zip(hf.keys(), symmetrize_func(list(hf.values()), degenerate_blk)))

    G_iw = make_gf_dlr_imfreq(fit_gf_dlr_moments(solver.results.G_tau, mesh,
                                                 {bl: [np.eye(n)] for bl, n in solver.gf_struct}, fit_eps))
    symmetrize(G_iw)
    Sigma_iw = G_iw.copy()
    if solver.results.F_tau is not None:
        F_iw = make_gf_dlr_imfreq(fit_gf_dlr_moments(solver.results.F_tau, mesh, {bl: [hf[bl]] for bl in hf}, fit_eps))
        symmetrize(F_iw)
        for bl, sigma in Sigma_iw:
            sigma << F_iw[bl] @ inverse(G_iw[bl])
    else:
        for i, (bl, sigma) in enumerate(Sigma_iw):
            sigma << iOmega_n - solver.h_loc0_mat[i] - Delta_iw[bl] - inverse(G_iw[bl])
    symmetrize(Sigma_iw)

    Sigma_dynamic = Sigma_iw.copy()
    for bl, g in Sigma_dynamic:
        g.data[:] -= hf[bl]
    return {
        'G_iw': G_iw,
        'G_tau': solver.results.G_tau,
        'Sigma_iw': Sigma_iw,
        'Sigma_dynamic': Sigma_dynamic,
        'Sigma_HartreeFock': list(hf.values()),
    }


# =============================================================================
# Polarizability and screened interaction
# =============================================================================

def postprocess_pi(solver, degenerate_blk=None, symmetrize_func=None):
    """The charge channel of the retarded interaction at the nodes of D0's DLR mesh, from nn_nu_dlr summed over
    spins: chi, Pi and W = U' - U' chi U' less the static U' of h_int (triqs.solver_utils, target (n_orb, n_orb))."""
    def symmetrize(gf):
        if symmetrize_func is not None and degenerate_blk is not None:
            gf << symmetrize_func(gf, degenerate_blk)

    U = density_interaction(solver.h_int, solver.D0_iw_dlr, solver.gf_struct)
    orb = orbitals(solver.gf_struct)
    nn, coef = solver.results.nn_nu_dlr, {}

    def nn_at(x, y, w):
        if (x[0], y[0]) not in coef:
            coef[x[0], y[0]] = make_gf_dlr(nn[x[0], y[0]])
        return coef[x[0], y[0]](w)[x[1], y[1]]

    # The identity's pairs: beta <N_a> at nu = 0, from the segment time averages of nn's own samples
    dens, n_orb = solver.results.densities, len(orb)
    N = [(dens[up[0]][up[1]] + dens[dn[0]][dn[1]]).real for up, dn in orb] + [1.0]
    nn_orb = Gf(mesh=U.mesh, target_shape=(n_orb + 1, n_orb + 1))
    nn_orb.data[:, :n_orb, :n_orb] = [[[sum(nn_at(x, y, w) for x in a for y in b) for b in orb] for a in orb] for w in U.mesh]
    w0 = [w.index for w in U.mesh].index(0)
    nn_orb.data[w0, :, n_orb] = nn_orb.data[w0, n_orb, :] = U.mesh.beta * np.array(N)
    chi = charge_susceptibility(nn_orb)
    symmetrize(chi)

    Pi = polarization(chi, U)
    V = static_density_interaction(solver.h_int, solver.gf_struct)
    W = U.copy()
    W.data[:] = U.data - U.data @ chi.data @ U.data - V
    symmetrize(Pi)
    symmetrize(W)
    return {'Pi_iw': Pi, 'W_iw': W, 'Chi_iw': chi}


# =============================================================================
# Top-level post-processing dispatcher
# =============================================================================

def postprocess(
    solver,
    symmetrize_func=None,
    dlr=False,
    **post_proc_params,
):
    if dlr:
        pp_results = postprocess_sigma_dlr(solver, post_proc_params['fit_eps'], symmetrize_func,
                                           post_proc_params['degenerate_blk'])
    else:
        pp_results = postprocess_sigma(solver, symmetrize_func, **post_proc_params)

    has_chi = solver.D0_iw_dlr is not None and getattr(solver.results, 'nn_nu_dlr', None) is not None
    if has_chi:
        deg_blk = post_proc_params['degenerate_blk']
        deg_blk_2e = (
            [np.array(blks[:len(blks) // 2]) for blks in deg_blk]
            if deg_blk else None
        )
        pp_results.update(postprocess_pi(solver, deg_blk_2e, symmetrize_func))

    wmax = post_proc_params.get('dlr_wmax')
    eps = post_proc_params.get('dlr_eps')
    if not dlr and wmax is not None and eps is not None:
        from triqs.solver_utils import make_gf_dlr_imfreq
        # Only decaying functions go on the DLR (Pi_iw, W_iw, Chi_iw are on D0's DLR nodes already). Sigma_iw on the
        # same nodes is Sigma_dynamic + Sigma_HartreeFock, node values only: its constant has no DLR, and a DLR fit of
        # it rings (+-0.15 at n >= 9, benchmarks 11-28). Fit Sigma_dynamic and add Sigma_HartreeFock instead.
        for k in ('Sigma_dynamic', 'G_iw'):
            pp_results[k] = make_gf_dlr_imfreq(pp_results[k], w_max=wmax, eps=eps)
        pp_results['Sigma_iw'] = pp_results['Sigma_dynamic'].copy()
        for (_, g), hf in zip(pp_results['Sigma_iw'], pp_results['Sigma_HartreeFock']):
            g.data[:] += hf

    return pp_results
