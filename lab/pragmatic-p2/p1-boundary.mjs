// SPDX-License-Identifier: GPL-2.0-only
// P1 is descriptive, not a source of calibrated comparable synthetic pairs.
function assessP1(r){
 const known=r?.contract==="pragmatic_p1_report_v1"&&r.scope==="offline_lab";
 const valid=known&&r.pageView==="visible_single_page"&&[2,5].includes(r.current?.bandGHz);
 const signal=valid&&r.current.signal?.status==="observed";
 const target=valid&&r.current.alternative?.status==="recent_unverified_report";
 const reason=!known?"invalid_p1_report":!valid?"association_or_view_unknown":!signal||!target?"missing_comparable_pair":"uncalibrated_cross_direction_evidence";
 return {kind:"abstain",reason,target:null,action:false,authority:false,scope:"p1_historical_negative_control"};
}
export {assessP1};
