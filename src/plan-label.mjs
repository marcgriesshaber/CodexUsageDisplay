const PLAN_LABEL_MAX_LENGTH = 20;
const PLAN_LABEL_PATTERN = /^[A-Za-z0-9](?:[A-Za-z0-9 +_-]*[A-Za-z0-9])?$/;

export function normalizePlanLabelOverride(value) {
  if (value == null || value === "") return null;
  if (typeof value !== "string") {
    throw new Error("Plan label must be a string");
  }

  const label = value.trim();
  if (
    label.length === 0 ||
    label.length > PLAN_LABEL_MAX_LENGTH ||
    !PLAN_LABEL_PATTERN.test(label)
  ) {
    throw new Error(
      `Plan label must be 1-${PLAN_LABEL_MAX_LENGTH} ASCII letters, numbers, spaces, +, _, or -`,
    );
  }
  return label.toUpperCase();
}
export function devicePlanLabel(planType, override = null) {
  const explicit = normalizePlanLabelOverride(override);
  if (explicit) return explicit;

  switch (typeof planType === "string" ? planType.toLowerCase() : "") {
    case "pro":
      return "PRO";
    case "plus":
      return "PLUS";
    default:
      return null;
  }
}
