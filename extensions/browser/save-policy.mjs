// 候选仅跨一次顶层导航有效。这里只核对导航证据，后台在写入前另行复核固定成功页和保险库会话。
// 会话存储按浏览器标签隔离，候选的有效期从表单提交时起算。
export const candidateKey = tabID => 'pending-login-' + tabID;
export const lifetime = 120_000;

const present = value => typeof value === 'string' && value.length > 0;

// 不支持文档标识的浏览器仍可手动确认，不能把两次缺失的标识视作同一文档。
function eligibleInTab(candidate, tabID) {
  return candidate?.automatic === true && Number.isSafeInteger(tabID) && tabID >= 0 &&
    candidate.tabID === tabID && present(candidate.documentId) &&
    present(candidate.url) && present(candidate.successURL) && candidate.url !== candidate.successURL;
}

// 服务端在提交后跳转到成功页是正常流程，用户主动跳转和页面脚本跳转不能证明提交成功。
function allowsSubmission(qualifiers = []) {
  return Array.isArray(qualifiers) && qualifiers.every(q =>
    present(q) && !['forward_back', 'client_redirect', 'from_address_bar'].includes(q));
}

// 第一次导航就要绑定同标签的新文档。证据不完整时永久取消此候选的自动保存资格。
export function committedCandidate(candidate, navigation) {
  if (!eligibleInTab(candidate, navigation?.tabId) || candidate.committed ||
      navigation.url !== candidate.successURL || navigation.frameId !== 0 ||
      !present(navigation.documentId) || navigation.documentId === candidate.documentId ||
      navigation.transitionType !== 'form_submit' || !allowsSubmission(navigation.transitionQualifiers)) {
    return {...candidate, automatic:false};
  }
  return {...candidate, committed:navigation.documentId};
}

// 只接受浏览器提供的整数状态码和有效时钟，拒绝消息中的隐式数字转换。
export function canAutoSave(candidate, sender, evidence, now = Date.now()) {
  return eligibleInTab(candidate, sender?.tab?.id) && sender.frameId === 0 &&
    present(candidate.committed) && candidate.committed !== candidate.documentId &&
    candidate.committed === sender.documentId && candidate.successURL === sender.url &&
    present(candidate.username) && Number.isSafeInteger(candidate.time) && Number.isSafeInteger(now) &&
    now >= candidate.time && now - candidate.time < lifetime &&
    evidence?.navigation === 'navigate' && Number.isInteger(evidence.status) &&
    evidence.status >= 200 && evidence.status < 300 && evidence.loginFormAbsent === true;
}
