const form = document.querySelector("#authForm");
const error = document.querySelector("#authError");
let bootstrap = false;

async function init() {
  try {
    const identity = await fetch("/api/me", {cache: "no-store"});
    if (identity.ok) {
      window.location.replace("/");
      return;
    }
  } catch {
    // O formulário local permanece disponível quando a federação não responde.
  }

  try {
    const response = await fetch("/api/auth/bootstrap", {cache: "no-store"});
    bootstrap = (await response.json()).open;
    if (bootstrap) {
      document.querySelector("#formTitle").textContent = "Crie a conta administradora";
      document.querySelector("#formLead").textContent =
        "Este é o primeiro acesso. A conta criada administrará os demais usuários.";
      document.querySelector("#nameField").hidden = false;
      document.querySelector("[name=name]").required = true;
      document.querySelector("[name=password]").minLength = 12;
      document.querySelector("[name=password]").autocomplete = "new-password";
      document.querySelector("#submitLabel").textContent = "Criar conta e entrar";
    }
  } catch {
    error.textContent = "O banco de dados não está disponível.";
  }
}

form.addEventListener("submit", async (event) => {
  event.preventDefault();
  error.textContent = "";
  const button = form.querySelector("button");
  button.disabled = true;
  const body = Object.fromEntries(new FormData(form));
  if (bootstrap) body.role = "admin";
  try {
    const response = await fetch(bootstrap ? "/api/auth/register" : "/api/auth/login", {
      method: "POST",
      headers: {"Content-Type": "application/json"},
      body: JSON.stringify(body)
    });
    if (!response.ok) {
      const data = await response.json();
      throw new Error(data.detail || "Não foi possível entrar.");
    }
    window.location.href = "/";
  } catch (reason) {
    error.textContent = reason.message;
  } finally {
    button.disabled = false;
  }
});

init();
