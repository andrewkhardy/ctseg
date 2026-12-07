"""
Generic solver interface for CT-SEG.

Provides a functional API to the triqs_ctseg solver with:
- One input form: Delta_iw (and D0_iw) on MeshDLRImFreq, an ImFreq input taken there by triqs.solver_utils.dlr_inputs
- Dynamic or static Coulomb interactions
- Optional post-processing for self-energy and polarization extraction
"""

import numpy as np
import triqs.utility.mpi as mpi

from triqs.gfs import MeshDLRImFreq, make_gf_imtime
from triqs.operators import Operator
from triqs.operators.util.extractors import block_matrix_from_op, op_from_block_matrix
from triqs.solver_utils import SolverResults, dlr_inputs

from triqs_ctseg import Solver
from . import postprocessing


def _canonicalize_h_loc0(h_loc0, gf_struct):
    """Normalize h_loc0 into (Operator, block-matrix array) regardless of input form.

    Accepts either a many_body_operator or an iterable of dense block matrices
    (one per block in gf_struct).
    """
    if isinstance(h_loc0, Operator):
        return h_loc0, block_matrix_from_op(h_loc0, gf_struct)
    bl = np.empty(len(h_loc0), dtype=object)
    bl[:] = [np.asarray(m) for m in h_loc0]
    return op_from_block_matrix(bl, gf_struct), bl


_POST_PROC_DEFAULTS = {
    'perform_tail_fit': False,
    'fit_max_moment': 3,
    'fit_min_w': None,
    'fit_max_w': None,
    'fit_min_n': None,
    'fit_max_n': None,
    'analytic_hf': False,
    'degenerate_blk': None,
    'fit_eps': None,
}


def _prepare_solver(
    Delta_iw,
    gf_struct,
    h_loc0_bl,
    h_int,
    solve_density_only=False,
    input_is_dlr=True,
    raw=False,
    has_D0=False,
    **solver_interface_params,
):
    """Prepare the CT-SEG solver instance and split parameters into solver/post-processing.

    The DLR of Delta_iw sets the post-processing's DLR only when the caller's input was on one (input_is_dlr), so an
    ImFreq caller keeps ImFreq results."""
    mesh = Delta_iw.mesh
    beta = mesh.beta

    solver_params = solver_interface_params.copy()

    n_iw = solver_params.pop('n_iw', 1025)
    n_tau = solver_params.pop('n_tau', 10001)
    n_tau_bosonic = solver_params.pop('n_tau_bosonic', n_tau)

    if not raw:  # what the post-processing reads; a raw run keeps the solver's defaults and what is asked
        solver_params['measure_densities'] = True
        solver_params['measure_G_tau'] = not solve_density_only
        solver_params['measure_F_tau'] = not solve_density_only
        solver_params['measure_nn_tau'] = not solve_density_only
        # chi(i nu) on the DLR mesh, which postprocess_pi turns into Pi and W
        solver_params['measure_nn_nu_dlr'] = not solve_density_only and has_D0

    if isinstance(mesh, MeshDLRImFreq):
        if input_is_dlr:
            solver_params.setdefault('dlr_wmax', mesh.w_max)
            solver_params.setdefault('dlr_eps', mesh.eps)
        max_dlr_idx = max(abs(iw.index) for iw in mesh)
        if max_dlr_idx > n_iw:
            mpi.report(f"WARNING: n_iw = {n_iw} is smaller than the maximum DLR frequency index"
                       f" ({max_dlr_idx}). Setting n_iw to {max_dlr_idx+1}.")
            n_iw = max_dlr_idx + 1

    S = Solver(gf_struct=gf_struct, beta=beta, n_tau=n_tau, n_tau_bosonic=n_tau_bosonic)
    # Solver does not expose these as attributes; postprocess_sigma relies on them
    S.n_iw = n_iw
    S.beta = beta
    S.gf_struct = gf_struct
    S.h_int = h_int
    S.h_loc0_mat = h_loc0_bl

    post_proc_params = {k: solver_params.pop(k, default) for k, default in _POST_PROC_DEFAULTS.items()}
    # the results are sampled on the DLR the solver measures nn_nu_dlr on
    post_proc_params['dlr_wmax'] = solver_params.get('dlr_wmax')
    post_proc_params['dlr_eps'] = solver_params.get('dlr_eps')

    return S, n_tau, solver_params, post_proc_params


def _prepare_delta_tau(S, Delta_iw, D0_iw, n_tau):
    """Delta(tau) and D0(tau) on the solver's tau meshes, sampled from their DLR (as CT-HYB's solve_generic)."""
    S.Delta_tau << make_gf_imtime(Delta_iw, n_tau)
    if D0_iw is not None:
        for name1, name2 in D0_iw.indices:
            n_tau_b = len(S.D0_tau[name1, name2].mesh)
            S.D0_tau[name1, name2] << make_gf_imtime(D0_iw[name1, name2], n_tau_b)


# =============================================================================
# Main solve functions
# =============================================================================

def _run_solver(Delta_iw, h_loc0, h_int, D0_iw, solve_density_only, raw=False, dlr=False, **params):
    """Set up the solver, run MC, and return (S, post_proc_params).

    Delta_iw and D0_iw go to MeshDLRImFreq through triqs.solver_utils.dlr_inputs, an ImFreq input with the DLR of
    dlr_wmax and dlr_eps (dlr_wmax unset: the smallest that reproduces it), raising when none does. Every
    solver's solve_generic samples its inputs from that DLR, so CT-SEG, CT-HYB and CT-INT see the same Delta."""
    input_is_dlr = isinstance(Delta_iw.mesh, MeshDLRImFreq)
    Delta_iw, D0_iw = dlr_inputs(Delta_iw, D0_iw, params.get('dlr_wmax'), params.get('dlr_eps', 1e-10))
    gf_struct = [(bl, gf.target_shape[0]) for (bl, gf) in Delta_iw]
    h_loc0_op, h_loc0_bl = _canonicalize_h_loc0(h_loc0, gf_struct)

    S, n_tau, solver_params, post_proc_params = _prepare_solver(
        Delta_iw, gf_struct, h_loc0_bl, h_int,
        solve_density_only=solve_density_only, input_is_dlr=input_is_dlr or dlr, raw=raw, has_D0=D0_iw is not None,
        **params,
    )
    _prepare_delta_tau(S, Delta_iw, D0_iw, n_tau)
    S.Delta_iw_dlr = Delta_iw   # exact Delta(i w) for postprocess_sigma_dlr, where Delta_tau is its sampling
    S.D0_iw_dlr = D0_iw         # exact D0(i nu) for postprocess_pi, where D0_tau is its sampling

    mpi.report("Solving the impurity problem with CT-SEG"
               + (" for density" if solve_density_only else ""))
    S.solve(h_loc0=h_loc0_op, h_int=h_int, **solver_params)
    return S, post_proc_params


def solve_generic(
    Delta_iw,
    h_loc0,
    h_int,
    D0_iw=None,
    symmetrize_func=None,
    postprocess=True,
    dlr=False,
    **solver_interface_params,
):
    """Solve the impurity problem using CT-SEG.

    Parameters
    ----------
    Delta_iw : BlockGf
        Hybridization function on MeshDLRImFreq, or on MeshImFreq, taken to a DLR of dlr_wmax and dlr_eps
        (raising if none reproduces it).
    h_loc0 : Operator | list[np.ndarray]
        Local non-interacting Hamiltonian. Accepted as either a many_body_operator
        or an iterable of dense block matrices (one per block in Delta_iw).
    h_int : Operator
        Interaction Hamiltonian.
    D0_iw : Block2Gf, optional
        Bosonic Weiss field for dynamic interactions.
    symmetrize_func : callable, optional
        Symmetrization function for post-processing.
    postprocess : bool, optional
        False: the raw run, measuring the solver's defaults and what solver_interface_params ask (no F, nn forced
        on), as CT-HYB's postprocess=None; the result holds the Solver only.
    dlr : bool, optional
        As CT-HYB's and CT-INT's: every result on the nodes of Delta_iw's DLR mesh, G and Sigma from the DLR fits of
        G(tau) and F(tau) with their known moments held (postprocessing.postprocess_sigma_dlr); Pi_iw, W_iw and Chi_iw
        on D0_iw's nodes as without it. False: the regular-mesh Fourier transform and F/G of postprocess_sigma.
    **solver_interface_params
        Solver and post-processing parameters (n_iw, n_tau, n_cycles, etc.); with dlr, fit_eps (required): the eps of
        the DLR those fits use, about the noise of G(tau).

    Returns
    -------
    SolverResults
    """
    if dlr and not postprocess:
        raise ValueError("dlr=True returns its own results on the DLR nodes: postprocess must be True")
    S, post_proc_params = _run_solver(
        Delta_iw, h_loc0, h_int, D0_iw,
        solve_density_only=False, raw=not postprocess, dlr=dlr, **solver_interface_params,
    )
    if not postprocess:
        return SolverResults(Solver=S)
    if dlr and post_proc_params['perform_tail_fit']:
        raise ValueError("dlr=True fits G and F with their known moments: perform_tail_fit does not apply")

    pp_results = postprocessing.postprocess(S, symmetrize_func=symmetrize_func, dlr=dlr, **post_proc_params)
    result_kwargs = {k: v for k, v in pp_results.items() if v is not None}
    result_kwargs['Solver'] = S
    return SolverResults(**result_kwargs)


def solve_density(
    Delta_iw,
    h_loc0,
    h_int,
    D0_iw=None,
    **solver_interface_params,
):
    """Solve the impurity problem with CT-SEG, measuring only densities.

    Parameters
    ----------
    Delta_iw : BlockGf
        Hybridization function on MeshDLRImFreq, or on MeshImFreq, taken to a DLR of dlr_wmax and dlr_eps
        (raising if none reproduces it).
    h_loc0 : Operator | list[np.ndarray]
        Local non-interacting Hamiltonian. Accepted as either a many_body_operator
        or an iterable of dense block matrices (one per block in Delta_iw).
    h_int : Operator
        Interaction Hamiltonian.
    D0_iw : Block2Gf, optional
        Bosonic Weiss field for dynamic interactions.
    **solver_interface_params
        Solver parameters (n_iw, n_tau, n_cycles, etc.).

    Returns
    -------
    SolverResults
    """
    S, _ = _run_solver(
        Delta_iw, h_loc0, h_int, D0_iw,
        solve_density_only=True, **solver_interface_params,
    )
    return SolverResults(Solver=S)
